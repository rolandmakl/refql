#ifndef REFQL_CRUD_H
#define REFQL_CRUD_H

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory_resource>
#include <ranges>
#include <span>
#include <optional>
#include <utility>
#include <vector>

#include <refql/detail/mapping.hpp>
#include <refql/operations.hpp>
#include <refql/policy.hpp>
#include <refql/schema.hpp>
#include <refql/reflection/key.hpp>

namespace refql {

struct memory_resource;

namespace detail {

template<class T, std::size_t I = 0, class... Parts>
result<key_type_t<T>> decode_key(const auto& row, Parts&&... parts)
{
    auto part = read_value<key_part<T, I>>(row, I);
    if (!part)
        return refql::unexpected(std::move(part.error()));
    if constexpr (I + 1 == entity_descriptor<T>::key_columns.size())
        return make_key<T>(std::forward<Parts>(parts)..., std::move(*part));
    else
        return decode_key<T, I + 1>(row, std::forward<Parts>(parts)..., std::move(*part));
}

template<class T>
result<void> bind_key(auto& writer, int& slot, const key_type_t<T>& key)
{
    if constexpr (entity_descriptor<T>::key_columns.size() == 1) {
        return bind_value(writer, slot++, key);
    } else {
        result<void> status;
        template for (constexpr auto i : std::views::iota(std::size_t{}, entity_descriptor<T>::key_columns.size())) {
            status = bind_value(writer, slot++, key.template get<i>());
            if (!status)
                return status;
        }
        return status;
    }
}

// Preserve exact keys (including move-only domain types). Other arguments
// must be list-initializable without narrowing, e.g. int to int64_t.
template<class T, class K>
concept lookup_key = std::same_as<key_type_t<T>, K>
    || (std::convertible_to<const K&, key_type_t<T>>
        && requires(const K& value) { key_type_t<T>{value}; });

template<class T, class K>
auto key_writer(const K& key)
{
    return [&key](auto& writer) {
        int slot = 1;
        if constexpr (std::same_as<key_type_t<T>, K>)
            return bind_key<T>(writer, slot, key);
        else
            return bind_key<T>(writer, slot, key_type_t<T>{key});
    };
}

// The backend receives values in persisted order. An update always ends
// with its lookup key, independently of the member's declaration position.
template<bool Update, crud_entity T>
auto record_writer(const T& object, int first = 1)
{
    return [&object, first](auto& writer) -> result<void> {
        using descriptor = entity_descriptor<T>;
        constexpr bool skip_key = Update || descriptor::columns[descriptor::key_index].generated;
        int parameter = first;
        result<void> status;
        template for (constexpr auto i : std::views::iota(std::size_t{}, descriptor::members.size())) {
            constexpr auto field = descriptor::members[i];
            if constexpr (!skip_key || !descriptor::columns[i].primary_key) {
                status = bind_value(writer, parameter++, object.[:field:]);
                if (!status) {
                    constexpr auto name = column_name_of(field);
                    status.error().message = std::string(name) + ": " + status.error().message;
                    return status;
                }
            }
        }
        if constexpr (Update) {
            template for (constexpr auto i : descriptor::key_columns) {
                status = bind_value(writer, parameter++, object.[:descriptor::members[i]:]);
                if (!status)
                    return status;
            }
        }
        return status;
    };
}

// The same callbacks serve a connection and a reusable backend handle.
template<crud_entity T, class DB>
[[nodiscard]] result<key_type_t<T>> insert_impl(DB& db, table_metadata table, const T& object)
{
    auto write = detail::record_writer<false>(object);
    std::optional<key_type_t<T>> key;
    auto read_key = [&](const auto& row) -> result<void> {
        auto value = decode_key<T>(row);
        if (!value)
            return refql::unexpected(std::move(value.error()));
        key.emplace(std::move(*value));
        return {};
    };
    auto status = execute_insert(db, {table, write, read_key});
    if (!status)
        return refql::unexpected(std::move(status.error()));
    if (!key)
        return refql::unexpected(error{-1, -1, "backend returned no key", "insert"});
    return std::move(*key);
}

template<crud_entity T>
using inserted_keys = std::vector<key_type_t<T>>;

template<crud_entity T>
constexpr bool match_keys = !entity_descriptor<T>::columns[entity_descriptor<T>::key_index].generated
    && std::equality_comparable<key_type_t<T>> && std::swappable<key_type_t<T>>;

inline auto bulk_error(const char* message)
{
    return refql::unexpected(error{-1, -1, message, "insert_many"});
}

struct default_bulk {};

template<class... P>
struct bulk_options
{
    static constexpr bool supported = ((std::same_as<P, without_keys_t> || std::same_as<P, batch_size>) && ...);
    static constexpr bool sized = (std::same_as<P, batch_size> || ...);
    static constexpr bulk_output output = (std::same_as<P, without_keys_t> || ...)
        ? bulk_output::count : bulk_output::keys;
};

template<class... P>
struct bulk_options<policy_set<P...>> : bulk_options<P...> {};

template<>
struct bulk_options<default_bulk> : bulk_options<> {};

template<class T, class Policy>
concept grouped_insert = crud_entity<T> && bulk_options<Policy>::supported
    && (!bulk_options<Policy>::sized || match_keys<T>
        || (bulk_options<Policy>::output == bulk_output::count
            && entity_descriptor<T>::columns.size() >
               entity_descriptor<T>::columns[entity_descriptor<T>::key_index].generated));

template<crud_entity T, bulk_output Output>
using bulk_value = std::conditional_t<Output == bulk_output::count, std::int64_t, inserted_keys<T>>;

template<crud_entity T, class Policy>
result<std::size_t> group_size(auto& db, table_metadata table, std::size_t count, const Policy& options)
{
    if (!count)
        return bulk_error("expected a positive input count");
    constexpr auto output = bulk_options<Policy>::output;
    std::size_t width = 128;
    if constexpr (bulk_options<Policy>::sized) {
        const auto requested = [&] {
            if constexpr (std::same_as<Policy, batch_size>)
                return options.rows;
            else
                return options.template get<batch_size>().rows;
        }();
        if (requested) {
            if (!*requested)
                return bulk_error("batch size must be positive");
            width = *requested;
        } else if constexpr (requires { preferred_bulk_insert_size(db, table, output); }) {
            width = preferred_bulk_insert_size(db, table, output);
        }
    }
    if constexpr (output == bulk_output::count) {
        width = std::min(width, bulk_insert_limit(db, table, output));
    } else {
        // Bound worst-case key matching. Unmatchable keys need one statement each.
        constexpr std::size_t correlation_limit = match_keys<T> ? 512 : 1;
        width = std::min({width, correlation_limit, bulk_insert_limit(db, table)});
    }
    if (!width)
        return bulk_error("no row fits the backend parameter limit");
    return std::min(count, width);
}

template<crud_entity T>
auto group_writer(std::span<const T> input)
{
    return [input](auto& writer) -> result<void> {
        using descriptor = entity_descriptor<T>;
        constexpr int width = descriptor::columns.size() - descriptor::columns[descriptor::key_index].generated;
        int first = 1;
        for (const auto& object : input) {
            if (auto bound = record_writer<false>(object, first)(writer); !bound)
                return bound;
            first += width;
        }
        return {};
    };
}

template<crud_entity T, class Allocator>
result<void> insert_group(auto& target, table_metadata table, std::span<const T> input,
                          std::vector<key_type_t<T>, Allocator>& keys)
{
    const auto start = keys.size();
    auto write = group_writer(input);
    auto read = [&](const auto& row) -> result<void> {
        if (keys.size() - start == input.size())
            return bulk_error("too many returned keys");
        auto key = decode_key<T>(row);
        if (!key)
            return refql::unexpected(std::move(key.error()));
        keys.push_back(std::move(*key));
        return {};
    };
    if (auto status = execute_bulk_insert(target, {table, input.size(), write, read}); !status)
        return status;
    if (keys.size() - start != input.size())
        return bulk_error("missing returned keys");

    // RETURNING order is unspecified. Check the usual case in linear time,
    // searching only the unmatched part of this bounded group on a mismatch.
    if constexpr (match_keys<T>) {
        for (std::size_t i = 0; i < input.size(); ++i) {
            const auto& expected = key_fields(input[i]);
            auto current = keys.begin() + start + i;
            auto found = std::find_if(current, keys.end(), [&](const auto& key) {
                if constexpr (entity_descriptor<T>::key_columns.size() == 1)
                    return key == expected;
                else
                    return key.values() == expected;
            });
            if (found == keys.end())
                return bulk_error("returned key does not match a supplied key");
            if (current != found)
                std::iter_swap(current, found);
        }
    }
    return {};
}

template<crud_entity T>
result<void> insert_group(auto& target, table_metadata table, std::span<const T> input,
                          std::int64_t& total)
{
    auto write = group_writer(input);
    auto count = execute_bulk_insert_without_keys(target, {table, input.size(), write});
    if (!count)
        return refql::unexpected(std::move(count.error()));
    if (*count < 0 || *count > std::numeric_limits<std::int64_t>::max() - total)
        return bulk_error("invalid affected row count");
    total += *count;
    return {};
}

template<crud_entity T, bulk_output Output, class Handle>
class prepared_bulk
{
    Handle full_;
    std::optional<Handle> tail_;
    table_metadata table_;
    std::size_t count_;
    std::size_t width_;

public:
    prepared_bulk(Handle&& full, std::optional<Handle>&& tail, table_metadata table,
                  std::size_t count, std::size_t width)
        : full_(std::move(full)), tail_(std::move(tail)), table_(table), count_(count), width_(width) {}

    prepared_bulk(const prepared_bulk&) = delete;
    prepared_bulk& operator=(const prepared_bulk&) = delete;
    prepared_bulk(prepared_bulk&&) = default;
    prepared_bulk& operator=(prepared_bulk&&) = delete;

    [[nodiscard]] result<bulk_value<T, Output>> execute(std::span<const T> input)
    {
        return execute_into(input, bulk_value<T, Output>{});
    }

    template<std::same_as<memory_resource> Memory> requires (Output == bulk_output::keys)
    [[nodiscard]] auto execute(std::span<const T> input, Memory memory)
    {
        return execute_into(input, std::pmr::vector<key_type_t<T>>(&memory.resource));
    }

private:
    template<class OutputValue>
    result<OutputValue> execute_into(std::span<const T> input, OutputValue value)
    {
        if (input.size() != count_)
            return bulk_error("input size differs from prepared count");
        if constexpr (Output == bulk_output::keys)
            value.reserve(count_);
        while (!input.empty()) {
            auto group = input.first(std::min(width_, input.size()));
            auto& handle = group.size() == width_ ? full_ : *tail_;
            if (auto status = insert_group<T>(handle, table_, group, value); !status)
                return refql::unexpected(std::move(status.error()));
            input = input.subspan(group.size());
        }
        return value;
    }
};

template<crud_entity T, bulk_output Output>
auto prepare_groups(auto& db, table_metadata table, std::size_t count, result<std::size_t> width)
{
    auto prepare = [&](std::size_t rows) {
        if constexpr (Output == bulk_output::count)
            return prepare_bulk_insert(db, table, rows, Output);
        else
            return prepare_bulk_insert(db, table, rows);
    };
    using handle = typename decltype(prepare(count))::value_type;
    using output = result<prepared_bulk<T, Output, handle>>;
    if (!width)
        return output(refql::unexpected(std::move(width.error())));
    auto full = prepare(*width);
    if (!full)
        return output(refql::unexpected(std::move(full.error())));
    std::optional<handle> tail;
    if (auto remaining = count % *width) {
        auto stmt = prepare(remaining);
        if (!stmt)
            return output(refql::unexpected(std::move(stmt.error())));
        tail.emplace(std::move(*stmt));
    }
    return output(std::in_place, std::move(*full), std::move(tail), table, count, *width);
}

template<class DB, class T, class Policy>
concept ordered_insert_policy = crud_entity<T> && !bulk_options<Policy>::supported
    && entity_descriptor<T>::columns[entity_descriptor<T>::key_index].generated
    && requires(DB& db, table_metadata table, Policy policy) {
        prepare_ordered_insert(db, table, policy, ordered_use::prepared);
    };

template<crud_entity T, class Handle>
class prepared_ordered_insert
{
    Handle handle_;
    std::size_t count_;

public:
    prepared_ordered_insert(Handle&& handle, std::size_t count)
        : handle_(std::move(handle)), count_(count) {}

    prepared_ordered_insert(const prepared_ordered_insert&) = delete;
    prepared_ordered_insert& operator=(const prepared_ordered_insert&) = delete;
    prepared_ordered_insert(prepared_ordered_insert&&) = default;
    prepared_ordered_insert& operator=(prepared_ordered_insert&&) = delete;

    [[nodiscard]] result<inserted_keys<T>> execute(std::span<const T> input)
    {
        return execute_into(input, inserted_keys<T>{});
    }

    template<std::same_as<memory_resource> Memory>
    [[nodiscard]] auto execute(std::span<const T> input, Memory memory)
    {
        return execute_into(input, std::pmr::vector<key_type_t<T>>(&memory.resource));
    }

private:
    template<class OutputValue>
    result<OutputValue> execute_into(std::span<const T> input, OutputValue keys)
    {
        if (input.size() != count_)
            return bulk_error("input size differs from prepared count");
        keys.reserve(count_);
        auto write = [&](auto& slot) -> result<void> {
            if (slot.index >= count_)
                return bulk_error("invalid input index");
            return record_writer<false>(input[slot.index])(slot.writer);
        };
        auto read = [&](const auto& row) -> result<void> {
            if (keys.size() == count_)
                return bulk_error("too many returned keys");
            auto key = decode_key<T>(row);
            if (!key)
                return refql::unexpected(std::move(key.error()));
            keys.push_back(std::move(*key));
            return {};
        };
        if (auto status = execute_ordered_insert(handle_, {count_, write, read}); !status)
            return refql::unexpected(std::move(status.error()));
        if (keys.size() != count_)
            return bulk_error("missing returned keys");
        return keys;
    }
};

template<crud_entity T>
auto prepare_ordered(auto& db, std::size_t count, auto& policy, ordered_use use)
{
    table_metadata table = describe_table(db, std::type_identity<T>{});
    using handle = typename decltype(prepare_ordered_insert(db, table, policy, use))::value_type;
    using output = result<prepared_ordered_insert<T, handle>>;
    if (!count)
        return output(bulk_error("expected a positive count"));
    auto stmt = prepare_ordered_insert(db, table, policy, use);
    if (!stmt)
        return output(refql::unexpected(std::move(stmt.error())));
    return output(std::in_place, std::move(*stmt), count);
}

template<crud_entity T, class Output = T, class DB, class K, class Decoder = record_decoder<T>>
    requires detail::lookup_key<T, K>
[[nodiscard]] result<std::optional<Output>> find_impl(DB& db, table_metadata table, const K& key, Decoder decoder = {})
{
    auto write_key = detail::key_writer<T>(key);
    std::optional<Output> found;
    auto read = [&](const auto& row) -> result<void> {
        auto value = [&] {
            if constexpr (std::same_as<Output, T>)
                return read_record<T>(row);
            else
                return decoder.decode(row);
        }();
        if (!value)
            return refql::unexpected(std::move(value.error()));
        found.emplace(std::move(*value));
        return {};
    };
    auto status = execute_find(db, {table, write_key, read});
    if (!status)
        return refql::unexpected(std::move(status.error()));
    return found;
}

template<crud_entity T, class DB, class Decoder = record_decoder<T>, class Rows = std::vector<T>>
[[nodiscard]] result<Rows> list_impl(DB& db, table_metadata table, Decoder decoder = {}, Rows rows = {})
{
    auto read = [&](const auto& row) -> result<void> {
        auto value = decoder.decode(row);
        if (!value)
            return refql::unexpected(std::move(value.error()));
        rows.push_back(std::move(*value));
        return {};
    };
    auto status = execute_list(db, {table, read, rows});
    if (!status)
        return refql::unexpected(std::move(status.error()));
    return rows;
}

template<crud_entity T, class DB>
    requires (entity_descriptor<T>::columns.size() > entity_descriptor<T>::key_columns.size())
[[nodiscard]] result<std::int64_t> update_impl(DB& db, table_metadata table, const T& object)
{
    auto write = detail::record_writer<true>(object);
    return execute_update(db, {table, write});
}

template<crud_entity T, class DB, class K>
    requires detail::lookup_key<T, K>
[[nodiscard]] result<std::int64_t> erase_impl(DB& db, table_metadata table, const K& key)
{
    auto write_key = detail::key_writer<T>(key);
    return execute_erase(db, {table, write_key});
}

template<crud_entity T, crud_operation Kind, class Handle>
class prepared_operation
{
    Handle handle_;
    table_metadata table_;

public:
    prepared_operation(Handle&& handle, table_metadata table)
        : handle_(std::move(handle)), table_(table) {}

    prepared_operation(const prepared_operation&) = delete;
    prepared_operation& operator=(const prepared_operation&) = delete;
    prepared_operation(prepared_operation&&) = default;
    prepared_operation& operator=(prepared_operation&&) = delete;

    [[nodiscard]] auto execute(const T& object)
        requires (Kind == crud_operation::insert || Kind == crud_operation::update)
    {
        if constexpr (Kind == crud_operation::insert)
            return insert_impl<T>(handle_, table_, object);
        else
            return update_impl<T>(handle_, table_, object);
    }

    template<class K>
        requires (Kind == crud_operation::find || Kind == crud_operation::erase) && lookup_key<T, K>
    [[nodiscard]] auto execute(const K& key)
    {
        if constexpr (Kind == crud_operation::find)
            return find_impl<T>(handle_, table_, key);
        else
            return erase_impl<T>(handle_, table_, key);
    }

    template<class K, std::same_as<memory_resource> Memory>
        requires (Kind == crud_operation::find) && lookup_key<T, K>
    [[nodiscard]] auto execute(const K& key, Memory memory)
    {
        auto decoder = memory.template decoder<T>();
        return find_impl<T, typename decltype(decoder)::row_type>(handle_, table_, key, decoder);
    }

    template<std::same_as<memory_resource> Memory>
    [[nodiscard]] auto execute(Memory memory) requires (Kind == crud_operation::list)
    {
        auto decoder = memory.template decoder<T>();
        return list_impl<T>(handle_, table_, decoder, memory.template rows<typename decltype(decoder)::row_type>());
    }

    [[nodiscard]] auto execute() requires (Kind == crud_operation::list)
    {
        return list_impl<T>(handle_, table_);
    }
};

template<crud_entity T, crud_operation Kind, class DB>
auto prepare_operation(DB& db)
{
    table_metadata table = describe_table(db, std::type_identity<T>{});
    return prepare_crud(db, table, Kind).transform([table](auto&& handle) {
        return prepared_operation<T, Kind, std::remove_cvref_t<decltype(handle)>>{std::move(handle), table};
    });
}

template<class DB, class T, class Policy>
concept streamed_insert_policy = crud_entity<T> && !bulk_options<Policy>::supported
    && (entity_descriptor<T>::columns.size() > entity_descriptor<T>::columns[entity_descriptor<T>::key_index].generated)
    && requires(DB& db, const Policy& options) {
        prepare_streamed_insert(db, describe_table(db, std::type_identity<T>{}), options);
    };

template<crud_entity T, class Handle>
class prepared_streamed_insert
{
    Handle handle_;
    std::size_t count_;

public:
    prepared_streamed_insert(Handle&& handle, std::size_t count)
        : handle_(std::move(handle)), count_(count) {}

    prepared_streamed_insert(const prepared_streamed_insert&) = delete;
    prepared_streamed_insert& operator=(const prepared_streamed_insert&) = delete;
    prepared_streamed_insert(prepared_streamed_insert&&) = default;
    prepared_streamed_insert& operator=(prepared_streamed_insert&&) = delete;

    [[nodiscard]] result<std::int64_t> execute(std::span<const T> input)
    {
        if (input.size() != count_)
            return bulk_error("input size differs from prepared count");
        auto write = [input](auto& slot) -> result<void> {
            if (slot.index >= input.size())
                return bulk_error("invalid input index");
            return record_writer<false>(input[slot.index])(slot.writer);
        };
        return execute_streamed_insert(handle_, {count_, write});
    }
};

template<class P>
concept change_policy = std::same_as<P, default_bulk> || std::same_as<P, batch_size>
    || std::same_as<P, policy_set<batch_size>>;

// A backend must accept the complete policy for the requested operation.
// Size-only calls keep the common dispatch.
template<class T, class DB, class Policy>
concept lookup_policy = change_policy<Policy> || requires(DB& db, const Policy& options, std::size_t count) {
    prepare_bulk_find(db, describe_table(db, std::type_identity<T>{}), count, options);
};

template<class T, class DB, class Policy>
concept update_policy = change_policy<Policy> || requires(DB& db, const Policy& options, std::size_t count) {
    prepare_bulk_update(db, describe_table(db, std::type_identity<T>{}), count, options,
                        std::type_identity<key_type_t<T>>{});
};

template<class T>
concept change_entity = crud_entity<T> && std::equality_comparable<key_type_t<T>>;

template<crud_operation Kind>
auto change_error(const char* message)
{
    constexpr auto operation = Kind == crud_operation::find ? "find_many"
        : Kind == crud_operation::update ? "update_many" : "erase_many";
    return refql::unexpected(error{-1, -1, message, operation});
}

template<class T, crud_operation Kind>
using change_input = std::conditional_t<Kind == crud_operation::update, T, key_type_t<T>>;

// A grouped update needs a unique source for each target row. Check the
// whole range before writing, independently of the chosen statement width.
template<class T, crud_operation Kind>
result<void> check_change_keys(std::span<const change_input<T, Kind>> input)
{
    using key = key_type_t<T>;
    auto project = [](const auto& value) -> decltype(auto) {
        if constexpr (Kind == crud_operation::update)
            return key_fields(value);
        else
            return value;
    };
    bool increasing = true;
    for (std::size_t i = 0; i < input.size(); ++i) {
        const auto& id = project(input[i]);
        if (!(id == id))
            return change_error<Kind>("invalid non-reflexive key");
        if constexpr (std::totally_ordered<key>) {
            if (i && !(project(input[i - 1]) < id))
                increasing = false;
        } else {
            auto previous = input.first(i);
            if (std::ranges::find(previous, id, project) != previous.end())
                return change_error<Kind>("duplicate input key");
        }
    }
    if constexpr (std::totally_ordered<key>) {
        // Ordered batches need no allocation. For arbitrary order, sort
        // pointers so the original inputs and their execution order survive.
        if (increasing)
            return {};
        std::vector<const change_input<T, Kind>*> seen;
        seen.reserve(input.size());
        for (const auto& value : input)
            seen.push_back(std::addressof(value));
        auto dereference = [&](const auto* p) -> decltype(auto) { return project(*p); };
        std::ranges::sort(seen, {}, dereference);
        if (std::ranges::adjacent_find(seen, {}, dereference) != seen.end())
            return change_error<Kind>("duplicate input key");
    }
    return {};
}

template<crud_entity T, crud_operation Kind, class Handle>
class prepared_key_groups
{
    using input_type = change_input<T, Kind>;
    Handle full_;
    std::optional<Handle> tail_;
    table_metadata table_;
    std::size_t count_;
    std::size_t width_;

    result<std::int64_t> apply(Handle& handle, std::span<const input_type> group)
    {
        auto write = [group](auto& writer) -> result<void> {
            int slot = 1;
            for (const auto& value : group) {
                if constexpr (Kind == crud_operation::update) {
                    if (auto status = record_writer<true>(value, slot)(writer); !status)
                        return status;
                    slot += entity_descriptor<T>::columns.size();
                } else {
                    if (auto status = bind_key<T>(writer, slot, value); !status)
                        return status;
                }
            }
            return {};
        };
        if constexpr (Kind == crud_operation::update)
            return execute_update(handle, {table_, write});
        else
            return execute_erase(handle, {table_, write});
    }

public:
    prepared_key_groups(Handle&& full, std::optional<Handle>&& tail, table_metadata table,
                        std::size_t count, std::size_t width)
        : full_(std::move(full)), tail_(std::move(tail)), table_(table), count_(count), width_(width) {}

    prepared_key_groups(const prepared_key_groups&) = delete;
    prepared_key_groups& operator=(const prepared_key_groups&) = delete;
    prepared_key_groups(prepared_key_groups&&) = default;
    prepared_key_groups& operator=(prepared_key_groups&&) = delete;

    [[nodiscard]] result<std::vector<std::optional<T>>> execute(std::span<const input_type> input)
        requires (Kind == crud_operation::find)
    {
        return lookup(input, record_decoder<T>{}, std::vector<std::optional<T>>{});
    }

    template<std::same_as<memory_resource> Memory>
    [[nodiscard]] auto execute(std::span<const input_type> input, Memory memory)
        requires (Kind == crud_operation::find)
    {
        auto decoder = memory.template decoder<T>();
        using output = std::optional<typename decltype(decoder)::row_type>;
        return lookup(input, decoder, std::pmr::vector<output>(&memory.resource));
    }

private:
    template<class Rows>
    result<Rows> lookup(std::span<const input_type> input, const auto& prototype, Rows rows)
    {
        if (input.size() != count_)
            return change_error<Kind>("input size differs from prepared count");
        rows.reserve(count_);
        while (!input.empty()) {
            auto group = input.first(std::min(width_, input.size()));
            auto write = [group](auto& writer) -> result<void> {
                int slot = 1;
                for (const auto& key : group)
                    if (auto bound = bind_key<T>(writer, slot, key); !bound)
                        return bound;
                return {};
            };
            const auto end = rows.size() + group.size();
            auto decoder = prototype; // The tail can use a separate statement and layout.
            auto read = [&](const auto& row) -> result<void> {
                if (rows.size() == end)
                    return change_error<Kind>("multiple matches for a key");
                if (!row.match) {
                    rows.emplace_back(std::nullopt);
                    return {};
                }
                auto value = decoder.decode(*row.match);
                if (!value)
                    return refql::unexpected(std::move(value.error()));
                rows.emplace_back(std::move(*value));
                return {};
            };
            auto& handle = group.size() == width_ ? full_ : *tail_;
            if (auto status = execute_bulk_find(handle, {table_, write, read}); !status)
                return refql::unexpected(std::move(status.error()));
            if (rows.size() != end)
                return change_error<Kind>("missing lookup result");
            input = input.subspan(group.size());
        }
        return rows;
    }

public:

    [[nodiscard]] result<std::int64_t> execute(std::span<const input_type> input)
        requires (Kind != crud_operation::find)
    {
        if (input.size() != count_)
            return change_error<Kind>("input size differs from prepared count");
        if (auto valid = check_change_keys<T, Kind>(input); !valid)
            return refql::unexpected(std::move(valid.error()));
        std::int64_t total = 0;
        while (!input.empty()) {
            auto group = input.first(std::min(width_, input.size()));
            auto affected = apply(group.size() == width_ ? full_ : *tail_, group);
            if (!affected)
                return refql::unexpected(std::move(affected.error()));
            if (*affected < 0 || *affected > std::numeric_limits<std::int64_t>::max() - total)
                return change_error<Kind>("invalid affected row count");
            total += *affected;
            input = input.subspan(group.size());
        }
        return total;
    }
};

template<crud_operation Kind, class Policy>
result<std::size_t> key_group_width(std::size_t count, change_limits limits, const Policy& options)
{
    if (!count)
        return change_error<Kind>("expected a positive count");
    std::size_t requested = 128;
    if constexpr (std::same_as<Policy, batch_size>)
        requested = options.rows.value_or(limits.preferred);
    else if constexpr (bulk_options<Policy>::sized)
        requested = options.template get<batch_size>().rows.value_or(limits.preferred);
    if (!requested)
        return change_error<Kind>("batch size must be positive");
    const auto width = std::min({count, requested, limits.maximum});
    if (!width)
        return change_error<Kind>("no row fits the backend parameter limit");
    return width;
}

template<crud_entity T, crud_operation Kind, class Policy>
auto prepare_groups(auto& db, const auto& table, std::size_t count, std::size_t width, const Policy& options)
{
    auto prepare = [&](std::size_t size) {
        if constexpr (Kind == crud_operation::find && !change_policy<Policy>)
            return prepare_bulk_find(db, table, size, options);
        else if constexpr (Kind == crud_operation::update && !change_policy<Policy>)
            return prepare_bulk_update(db, table, size, options, std::type_identity<key_type_t<T>>{});
        else
            return prepare_bulk_change(db, table, Kind, size);
    };
    auto full = prepare(width);
    using handle = typename decltype(full)::value_type;
    using output = result<prepared_key_groups<T, Kind, handle>>;
    if (!full)
        return output(refql::unexpected(std::move(full.error())));
    std::optional<handle> tail;
    if (auto remaining = count % width) {
        auto stmt = prepare(remaining);
        if (!stmt)
            return output(refql::unexpected(std::move(stmt.error())));
        tail.emplace(std::move(*stmt));
    }
    return output(std::in_place, std::move(*full), std::move(tail), table, count, width);
}

template<crud_entity T, crud_operation Kind, class Policy>
auto prepare_key_groups(auto& db, std::size_t count, const Policy& options)
{
    auto table = describe_table(db, std::type_identity<T>{});
    return key_group_width<Kind>(count, bulk_change_limits(db, table, Kind), options)
        .and_then([&](std::size_t width) { return prepare_groups<T, Kind>(db, table, count, width, options); });
}

// A single-use backend handle can skip named statement setup. Keep preparation
// for multiple groups so all statement shapes are checked before the first write.
template<crud_entity T, crud_operation Kind, class Policy>
auto run_key_groups(auto& db, std::size_t count, const Policy& options, auto run)
{
    auto table = describe_table(db, std::type_identity<T>{});
    return key_group_width<Kind>(count, bulk_change_limits(db, table, Kind), options)
        .and_then([&](std::size_t width) {
            if (width == count) {
                [[maybe_unused]] auto direct = [&](auto handle) {
                    prepared_key_groups<T, Kind, decltype(handle)> group(
                        std::move(handle), {}, table, count, count);
                    return run(group);
                };
                if constexpr (Kind == crud_operation::find && !change_policy<Policy>) {
                    if constexpr (requires { direct_bulk_find(db, table, count, options); })
                        return direct(direct_bulk_find(db, table, count, options));
                } else if constexpr (Kind == crud_operation::update && !change_policy<Policy>) {
                    constexpr std::type_identity<key_type_t<T>> key{};
                    if constexpr (requires { direct_bulk_update(db, table, count, options, key); })
                        return direct(direct_bulk_update(db, table, count, options, key));
                } else if constexpr (requires { direct_bulk_change(db, table, Kind, count); }) {
                    return direct(direct_bulk_change(db, table, Kind, count));
                }
            }
            auto plan = prepare_groups<T, Kind>(db, table, count, width, options);
            return plan.and_then(run);
        });
}

template<crud_entity T, class Plan, class R>
auto execute_keys(Plan& plan, R& keys, auto... options)
{
    if constexpr (std::same_as<key_type_t<T>, std::ranges::range_value_t<R>>) {
        return plan.execute(std::span<const key_type_t<T>>(keys), options...);
    } else {
        std::vector<key_type_t<T>> converted;
        converted.reserve(std::ranges::size(keys));
        for (const auto& key : keys)
            converted.push_back(key_type_t<T>{key});
        return plan.execute(converted, options...);
    }
}

} // namespace detail

/// Insert one entity and return its persisted key. Generated fields are omitted. The argument stays unchanged.
template<crud_entity T, class DB>
[[nodiscard]] result<key_type_t<T>> insert(DB& db, const T& object)
{
    return detail::insert_impl<T>(db, describe_table(db, std::type_identity<T>{}), object);
}

namespace detail {

template<class T, class Policy, class Value>
result<Value> insert_groups(auto& db, std::span<const T> input, Policy options, Value value, auto... storage)
{
    constexpr auto output = bulk_options<Policy>::output;
    if (input.empty())
        return value;
    table_metadata table = describe_table(db, std::type_identity<T>{});
    auto size = detail::group_size<T>(db, table, input.size(), options);
    if (!size)
        return refql::unexpected(std::move(size.error()));
    const auto width = *size;
    if (input.size() / width >= 2) {
        if constexpr (output == bulk_output::keys) {
            auto prepared = detail::prepare_groups<T, output>(db, table, input.size(), width);
            if (!prepared)
                return refql::unexpected(std::move(prepared.error()));
            return prepared->execute(input, storage...);
        } else {
            // Reuse the full statement and submit a short count-only tail directly.
            auto full = prepare_bulk_insert(db, table, width, output);
            if (!full)
                return refql::unexpected(std::move(full.error()));
            while (input.size() >= width) {
                if (auto status = detail::insert_group<T>(*full, table, input.first(width), value); !status)
                    return refql::unexpected(std::move(status.error()));
                input = input.subspan(width);
            }
        }
    }
    if constexpr (output == bulk_output::keys)
        value.reserve(input.size());
    while (!input.empty()) {
        auto group = input.first(std::min(width, input.size()));
        if (auto status = detail::insert_group<T>(db, table, group, value); !status)
            return refql::unexpected(std::move(status.error()));
        input = input.subspan(group.size());
    }
    return value;
}

} // namespace detail

/// Return persisted keys in input order, or the affected count with without_keys.
/// No implicit transaction. Earlier groups may have succeeded on failure.
template<class DB, std::ranges::contiguous_range R, class Policy = detail::default_bulk>
    requires std::ranges::sized_range<R> && detail::grouped_insert<std::ranges::range_value_t<R>, Policy>
[[nodiscard]] auto insert_many(DB& db, R&& objects, Policy options = {})
    -> result<detail::bulk_value<std::ranges::range_value_t<R>, detail::bulk_options<Policy>::output>>
{
    using T = std::ranges::range_value_t<R>;
    constexpr auto output = detail::bulk_options<Policy>::output;
    std::span<const T> input(objects);
    detail::bulk_value<T, output> value{};
    return detail::insert_groups(db, input, std::move(options), std::move(value));
}

/// Opt into a backend policy that returns generated keys in input order.
template<class DB, std::ranges::contiguous_range R, class Policy>
    requires std::ranges::sized_range<R>
          && detail::ordered_insert_policy<DB, std::ranges::range_value_t<R>, Policy>
[[nodiscard]] auto insert_many(DB& db, R&& objects, Policy policy)
    -> result<detail::inserted_keys<std::ranges::range_value_t<R>>>
{
    using T = std::ranges::range_value_t<R>;
    std::span<const T> input(objects);
    if (input.empty())
        return detail::inserted_keys<T>{};
    auto prepared = detail::prepare_ordered<T>(db, input.size(), policy, ordered_use::immediate);
    if (!prepared)
        return refql::unexpected(std::move(prepared.error()));
    return prepared->execute(input);
}

/// Prepare a policy-specific operation for exactly count generated-key inputs.
template<crud_entity T, class DB, class Policy>
    requires detail::ordered_insert_policy<DB, T, Policy>
[[nodiscard]] auto prepare_insert_many(DB& db, std::size_t count, Policy policy)
{
    return detail::prepare_ordered<T>(db, count, policy, ordered_use::prepared);
}

/// Resolve the group width once for repeated executions with exactly count entities.
template<crud_entity T, class DB, class Policy = detail::default_bulk>
    requires detail::grouped_insert<T, Policy>
[[nodiscard]] auto prepare_insert_many(DB& db, std::size_t count, Policy options = {})
{
    table_metadata table = describe_table(db, std::type_identity<T>{});
    return detail::prepare_groups<T, detail::bulk_options<Policy>::output>(
        db, table, count, detail::group_size<T>(db, table, count, options));
}

/// Prepare a count-only operation for a backend that streams individual inputs.
template<crud_entity T, class DB, class Policy>
    requires detail::streamed_insert_policy<DB, T, Policy>
[[nodiscard]] auto prepare_insert_many(DB& db, std::size_t count, Policy options)
{
    auto table = describe_table(db, std::type_identity<T>{});
    using handle = typename decltype(prepare_streamed_insert(db, table, options))::value_type;
    using output = result<detail::prepared_streamed_insert<T, handle>>;
    if (!count)
        return output(detail::bulk_error("expected a positive count"));
    auto plan = prepare_streamed_insert(db, table, options);
    if (!plan)
        return output(refql::unexpected(std::move(plan.error())));
    return output(std::in_place, std::move(*plan), count);
}

template<class DB, std::ranges::contiguous_range R, class Policy>
    requires std::ranges::sized_range<R>
          && detail::streamed_insert_policy<DB, std::ranges::range_value_t<R>, Policy>
[[nodiscard]] result<std::int64_t> insert_many(DB& db, R&& objects, Policy options)
{
    using T = std::ranges::range_value_t<R>;
    if (std::ranges::empty(objects))
        return 0;
    auto plan = prepare_insert_many<T>(db, std::ranges::size(objects), std::move(options));
    if (!plan)
        return refql::unexpected(std::move(plan.error()));
    return plan->execute(std::span<const T>(objects));
}

/// Load one owning record by key. An empty optional means no match. A failed result carries an error.
template<crud_entity T, class DB, class K>
    requires detail::lookup_key<T, K>
[[nodiscard]] result<std::optional<T>> find(DB& db, const K& key)
{
    return detail::find_impl<T>(db, describe_table(db, std::type_identity<T>{}), key);
}

/// Prepare a fixed number of ordered lookups, retaining at most two statement shapes.
template<crud_entity T, class DB, class Policy = detail::default_bulk>
    requires detail::lookup_policy<T, DB, Policy>
[[nodiscard]] auto prepare_find_many(DB& db, std::size_t count, Policy options = {})
{
    return detail::prepare_key_groups<T, crud_operation::find>(db, count, options);
}

/// One owning optional per input key, including duplicates. A miss leaves its position empty.
template<crud_entity T, class DB, std::ranges::contiguous_range R,
         class Policy = detail::default_bulk>
    requires std::ranges::sized_range<R> && detail::lookup_key<T, std::ranges::range_value_t<R>>
          && detail::lookup_policy<T, DB, Policy>
[[nodiscard]] result<std::vector<std::optional<T>>> find_many(DB& db, R&& keys, Policy options = {})
{
    if (std::ranges::empty(keys))
        return std::vector<std::optional<T>>{};
    return detail::run_key_groups<T, crud_operation::find>(db, std::ranges::size(keys), options,
        [&](auto& plan) { return detail::execute_keys<T>(plan, keys); });
}

/// Materialize all records in unspecified order. Use an ordered SELECT for stable pagination.
template<crud_entity T, class DB>
[[nodiscard]] result<std::vector<T>> list(DB& db)
{
    return detail::list_impl<T>(db, describe_table(db, std::type_identity<T>{}));
}

/// Write all persisted non-key members by primary key and return the affected row count.
template<crud_entity T, class DB>
    requires (entity_descriptor<T>::columns.size() > entity_descriptor<T>::key_columns.size())
[[nodiscard]] result<std::int64_t> update(DB& db, const T& object)
{
    return detail::update_impl<T>(db, describe_table(db, std::type_identity<T>{}), object);
}

/// Delete by key and return the affected row count. Zero is a successful miss.
template<crud_entity T, class DB, class K>
    requires detail::lookup_key<T, K>
[[nodiscard]] result<std::int64_t> erase(DB& db, const K& key)
{
    return detail::erase_impl<T>(db, describe_table(db, std::type_identity<T>{}), key);
}

/// Change distinct keys and report the sum of direct changes. Missing keys contribute zero.
template<detail::change_entity T, class DB, class Policy = detail::default_bulk>
    requires (entity_descriptor<T>::columns.size() > entity_descriptor<T>::key_columns.size()) && detail::update_policy<T, DB, Policy>
[[nodiscard]] auto prepare_update_many(DB& db, std::size_t count, Policy options = {})
{
    return detail::prepare_key_groups<T, crud_operation::update>(db, count, options);
}

template<detail::change_entity T, class DB, detail::change_policy Policy = detail::default_bulk>
[[nodiscard]] auto prepare_erase_many(DB& db, std::size_t count, Policy options = {})
{
    return detail::prepare_key_groups<T, crud_operation::erase>(db, count, options);
}

template<class DB, std::ranges::contiguous_range R, class Policy = detail::default_bulk>
    requires std::ranges::sized_range<R> && detail::change_entity<std::ranges::range_value_t<R>>
          && (entity_descriptor<std::ranges::range_value_t<R>>::columns.size() > entity_descriptor<std::ranges::range_value_t<R>>::key_columns.size())
          && detail::update_policy<std::ranges::range_value_t<R>, DB, Policy>
[[nodiscard]] result<std::int64_t> update_many(DB& db, R&& objects, Policy options = {})
{
    using T = std::ranges::range_value_t<R>;
    if (std::ranges::empty(objects))
        return 0;
    return detail::run_key_groups<T, crud_operation::update>(db, std::ranges::size(objects), options,
        [&](auto& plan) { return plan.execute(std::span<const T>(objects)); });
}

template<detail::change_entity T, class DB, std::ranges::contiguous_range R,
         detail::change_policy Policy = detail::default_bulk>
    requires std::ranges::sized_range<R> && detail::lookup_key<T, std::ranges::range_value_t<R>>
[[nodiscard]] result<std::int64_t> erase_many(DB& db, R&& keys, Policy options = {})
{
    if (std::ranges::empty(keys))
        return 0;
    return detail::run_key_groups<T, crud_operation::erase>(db, std::ranges::size(keys), options,
        [&](auto& plan) { return detail::execute_keys<T>(plan, keys); });
}

// These factories prepare immediately. The move-only result owns its
// backend handle. Each execute call binds fresh values synchronously.
template<crud_entity T, class DB>
[[nodiscard]] auto prepare_insert(DB& db)
{
    return detail::prepare_operation<T, crud_operation::insert>(db);
}

template<crud_entity T, class DB>
[[nodiscard]] auto prepare_find(DB& db)
{
    return detail::prepare_operation<T, crud_operation::find>(db);
}

template<crud_entity T, class DB>
[[nodiscard]] auto prepare_list(DB& db)
{
    return detail::prepare_operation<T, crud_operation::list>(db);
}

template<crud_entity T, class DB>
    requires (entity_descriptor<T>::columns.size() > entity_descriptor<T>::key_columns.size())
[[nodiscard]] auto prepare_update(DB& db)
{
    return detail::prepare_operation<T, crud_operation::update>(db);
}

template<crud_entity T, class DB>
[[nodiscard]] auto prepare_erase(DB& db)
{
    return detail::prepare_operation<T, crud_operation::erase>(db);
}

} // namespace refql

#endif // REFQL_CRUD_H
