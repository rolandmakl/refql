#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <ranges>
#include <span>
#include <optional>
#include <utility>
#include <vector>

#include <refql/detail/mapping.hpp>
#include <refql/operations.hpp>
#include <refql/policy.hpp>
#include <refql/schema.hpp>

namespace refql {

template<class T>
concept crud_entity = reflected_record<T>
    && (entity_descriptor<T>::key_index < entity_descriptor<T>::columns.size());

namespace detail {

template<crud_entity T>
inline constexpr auto key_member = entity_descriptor<T>::members[entity_descriptor<T>::key_index];

} // namespace detail

template<crud_entity T>
using key_type_t = [:std::meta::type_of(detail::key_member<T>):];

namespace detail {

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
        if constexpr (std::same_as<key_type_t<T>, K>)
            return bind_value(writer, 1, key);
        else
            return bind_value(writer, 1, key_type_t<T>{key});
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
        template for (constexpr auto field : descriptor::members) {
            if constexpr (!skip_key || field != key_member<T>) {
                status = bind_value(writer, parameter++, object.[:field:]);
                if (!status) {
                    constexpr auto name = column_name_of(field);
                    status.error().message = std::string(name) + ": " + status.error().message;
                    return status;
                }
            }
        }
        if constexpr (Update)
            status = bind_value(writer, parameter, object.[:key_member<T>:]);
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
        auto value = read_value<key_type_t<T>>(row, 0);
        if (!value)
            return std::unexpected(std::move(value.error()));
        key.emplace(std::move(*value));
        return {};
    };
    auto status = execute_insert(db, {table, write, read_key});
    if (!status)
        return std::unexpected(std::move(status.error()));
    if (!key)
        return std::unexpected(error{-1, -1, "backend returned no key", "insert"});
    return std::move(*key);
}

template<crud_entity T>
using inserted_keys = std::vector<key_type_t<T>>;

template<crud_entity T>
constexpr bool match_keys = !entity_descriptor<T>::columns[entity_descriptor<T>::key_index].generated
    && std::equality_comparable<key_type_t<T>> && std::swappable<key_type_t<T>>;

inline constexpr std::size_t bulk_group_limit = 128;

template<crud_entity T>
std::size_t group_size(auto& db, table_metadata table, std::size_t count)
{
    // One result per statement is the only unambiguous correlation for
    // generated keys or keys whose values cannot be compared.
    constexpr std::size_t maximum = match_keys<T> ? bulk_group_limit : 1;
    return std::min({count, maximum, bulk_insert_limit(db, table)});
}

inline auto bulk_error(const char* message)
{
    return std::unexpected(error{-1, -1, message, "insert_many"});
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

template<crud_entity T>
result<void> insert_group(auto& target, table_metadata table, std::span<const T> input,
                          inserted_keys<T>& keys)
{
    const auto start = keys.size();
    auto write = group_writer(input);
    auto read = [&](const auto& row) -> result<void> {
        if (keys.size() - start == input.size())
            return bulk_error("too many returned keys");
        auto key = read_value<key_type_t<T>>(row, 0);
        if (!key)
            return std::unexpected(std::move(key.error()));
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
            const auto& expected = input[i].[:key_member<T>:];
            auto current = keys.begin() + start + i;
            auto found = std::find(current, keys.end(), expected);
            if (found == keys.end())
                return bulk_error("returned key does not match a supplied key");
            if (current != found)
                std::iter_swap(current, found);
        }
    }
    return {};
}

template<crud_entity T, class Handle>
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

    [[nodiscard]] result<inserted_keys<T>> execute(std::span<const T> input)
    {
        if (input.size() != count_)
            return bulk_error("input size differs from prepared count");
        inserted_keys<T> keys;
        keys.reserve(count_);
        while (!input.empty()) {
            auto group = input.first(std::min(width_, input.size()));
            auto& handle = group.size() == width_ ? full_ : *tail_;
            if (auto status = insert_group<T>(handle, table_, group, keys); !status)
                return std::unexpected(std::move(status.error()));
            input = input.subspan(group.size());
        }
        return keys;
    }
};

template<crud_entity T>
auto prepare_groups(auto& db, table_metadata table, std::size_t count, std::size_t width)
{
    using handle = typename decltype(prepare_bulk_insert(db, table, width))::value_type;
    using output = result<prepared_bulk<T, handle>>;
    if (!width)
        return output(bulk_error("expected a positive count within the backend parameter limit"));
    auto full = prepare_bulk_insert(db, table, width);
    if (!full)
        return output(std::unexpected(std::move(full.error())));
    std::optional<handle> tail;
    if (auto remaining = count % width) {
        auto stmt = prepare_bulk_insert(db, table, remaining);
        if (!stmt)
            return output(std::unexpected(std::move(stmt.error())));
        tail.emplace(std::move(*stmt));
    }
    return output(std::in_place, std::move(*full), std::move(tail), table, count, width);
}

template<class DB, class T, class Policy>
concept ordered_insert_policy = crud_entity<T>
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
        if (input.size() != count_)
            return bulk_error("input size differs from prepared count");
        inserted_keys<T> keys;
        keys.reserve(count_);
        auto write = [&](auto& slot) -> result<void> {
            if (slot.index >= count_)
                return bulk_error("invalid input index");
            return record_writer<false>(input[slot.index])(slot.writer);
        };
        auto read = [&](const auto& row) -> result<void> {
            if (keys.size() == count_)
                return bulk_error("too many returned keys");
            auto key = read_value<key_type_t<T>>(row, 0);
            if (!key)
                return std::unexpected(std::move(key.error()));
            keys.push_back(std::move(*key));
            return {};
        };
        if (auto status = execute_ordered_insert(handle_, {count_, write, read}); !status)
            return std::unexpected(std::move(status.error()));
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
        return output(std::unexpected(std::move(stmt.error())));
    return output(std::in_place, std::move(*stmt), count);
}

template<crud_entity T, class DB, class K>
    requires detail::lookup_key<T, K>
[[nodiscard]] result<std::optional<T>> find_impl(DB& db, table_metadata table, const K& key)
{
    auto write_key = detail::key_writer<T>(key);
    std::optional<T> found;
    auto read = [&](const auto& row) -> result<void> {
        auto value = read_record<T>(row);
        if (!value)
            return std::unexpected(std::move(value.error()));
        found.emplace(std::move(*value));
        return {};
    };
    auto status = execute_find(db, {table, write_key, read});
    if (!status)
        return std::unexpected(std::move(status.error()));
    return found;
}

template<crud_entity T, class DB>
[[nodiscard]] result<std::vector<T>> list_impl(DB& db, table_metadata table)
{
    std::vector<T> rows;
    detail::record_decoder<T> decoder;
    auto read = [&](const auto& row) -> result<void> {
        auto value = decoder.decode(row);
        if (!value)
            return std::unexpected(std::move(value.error()));
        rows.push_back(std::move(*value));
        return {};
    };
    auto status = execute_list(db, {table, read, rows});
    if (!status)
        return std::unexpected(std::move(status.error()));
    return rows;
}

template<crud_entity T, class DB>
    requires (entity_descriptor<T>::columns.size() > 1)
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

} // namespace detail

/// Insert one entity and return its persisted key. Generated fields are omitted. The argument stays unchanged.
template<crud_entity T, class DB>
[[nodiscard]] result<key_type_t<T>> insert(DB& db, const T& object)
{
    return detail::insert_impl<T>(db, describe_table(db, std::type_identity<T>{}), object);
}

/// Insert a contiguous range and return persisted keys in input order.
/// No implicit transaction. Earlier groups may have succeeded on failure.
template<class DB, std::ranges::contiguous_range R>
    requires std::ranges::sized_range<R> && crud_entity<std::ranges::range_value_t<R>>
[[nodiscard]] auto insert_many(DB& db, R&& objects)
    -> result<detail::inserted_keys<std::ranges::range_value_t<R>>>
{
    using T = std::ranges::range_value_t<R>;
    std::span<const T> input(objects);
    detail::inserted_keys<T> keys;
    if (input.empty())
        return keys;
    table_metadata table = describe_table(db, std::type_identity<T>{});
    const auto width = detail::group_size<T>(db, table, input.size());
    if (!width)
        return detail::bulk_error("no row fits the backend parameter limit");
    if (input.size() / width >= 2) {
        auto prepared = detail::prepare_groups<T>(db, table, input.size(), width);
        if (!prepared)
            return std::unexpected(std::move(prepared.error()));
        return prepared->execute(input);
    }
    // Avoid server-side preparation when each statement runs only once.
    keys.reserve(input.size());
    while (!input.empty()) {
        auto group = input.first(std::min(width, input.size()));
        if (auto status = detail::insert_group<T>(db, table, group, keys); !status)
            return std::unexpected(std::move(status.error()));
        input = input.subspan(group.size());
    }
    return keys;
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
        return std::unexpected(std::move(prepared.error()));
    return prepared->execute(input);
}

/// Prepare a policy-specific operation for exactly count generated-key inputs.
template<crud_entity T, class DB, class Policy>
    requires detail::ordered_insert_policy<DB, T, Policy>
[[nodiscard]] auto prepare_insert_many(DB& db, std::size_t count, Policy policy)
{
    return detail::prepare_ordered<T>(db, count, policy, ordered_use::prepared);
}

/// Insert a contiguous range and return the affected row count. No keys are read.
/// The caller controls transactions. A later error can follow successful groups.
template<class DB, std::ranges::contiguous_range R>
    requires std::ranges::sized_range<R> && crud_entity<std::ranges::range_value_t<R>>
[[nodiscard]] result<std::int64_t> insert_many_without_keys(DB& db, R&& objects)
{
    using T = std::ranges::range_value_t<R>;
    std::span<const T> input(objects);
    if (input.empty())
        return 0;
    table_metadata table = describe_table(db, std::type_identity<T>{});
    const auto width = std::min({input.size(), detail::bulk_group_limit,
                                 bulk_insert_limit(db, table, bulk_output::count)});
    if (!width)
        return std::unexpected(error{-1, -1, "no row fits the backend parameter limit", "insert_many_without_keys"});

    std::int64_t total = 0;
    auto insert = [&](auto& target, std::size_t size) -> result<void> {
        auto write = detail::group_writer(input.first(size));
        auto count = execute_bulk_insert_without_keys(target, {table, size, write});
        if (!count)
            return std::unexpected(std::move(count.error()));
        if (*count < 0 || *count > std::numeric_limits<std::int64_t>::max() - total)
            return std::unexpected(error{-1, -1, "invalid affected row count", "insert_many_without_keys"});
        total += *count;
        input = input.subspan(size);
        return {};
    };

    // Prepare only a repeated full group. A short tail always runs once.
    if (input.size() / width >= 2) {
        auto full = prepare_bulk_insert(db, table, width, bulk_output::count);
        if (!full)
            return std::unexpected(std::move(full.error()));
        while (input.size() >= width)
            if (auto status = insert(*full, width); !status)
                return std::unexpected(std::move(status.error()));
    }
    while (!input.empty())
        if (auto status = insert(db, std::min(width, input.size())); !status)
            return std::unexpected(std::move(status.error()));
    return total;
}

/// Prepare for repeated executions with exactly count entities.
template<crud_entity T, class DB>
[[nodiscard]] auto prepare_insert_many(DB& db, std::size_t count)
{
    table_metadata table = describe_table(db, std::type_identity<T>{});
    return detail::prepare_groups<T>(db, table, count, detail::group_size<T>(db, table, count));
}

/// Load one owning record by key. An empty optional means no match. A failed result carries an error.
template<crud_entity T, class DB, class K>
    requires detail::lookup_key<T, K>
[[nodiscard]] result<std::optional<T>> find(DB& db, const K& key)
{
    return detail::find_impl<T>(db, describe_table(db, std::type_identity<T>{}), key);
}

/// Materialize all records in unspecified order. Use an ordered SELECT for stable pagination.
template<crud_entity T, class DB>
[[nodiscard]] result<std::vector<T>> list(DB& db)
{
    return detail::list_impl<T>(db, describe_table(db, std::type_identity<T>{}));
}

/// Write all persisted non-key members by primary key and return the affected row count.
template<crud_entity T, class DB>
    requires (entity_descriptor<T>::columns.size() > 1)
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
    requires (entity_descriptor<T>::columns.size() > 1)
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
