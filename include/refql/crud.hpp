#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <refql/detail/mapping.hpp>
#include <refql/operations.hpp>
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
auto record_writer(const T& object)
{
    return [&object](auto& writer) -> result<void> {
        using descriptor = entity_descriptor<T>;
        constexpr bool skip_key = Update || descriptor::columns[descriptor::key_index].generated;
        int parameter = 1;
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
