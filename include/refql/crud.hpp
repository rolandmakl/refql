#pragma once

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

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

} // namespace detail

// Each unqualified execute_* call selects a compiled backend overload by ADL.
// All metadata and callbacks are borrowed only until that call returns.
/// Insert one entity and return its persisted key. Generated fields are omitted. The argument stays unchanged.
template<crud_entity T, class DB>
[[nodiscard]] result<key_type_t<T>> insert(DB& db, const T& object)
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
    auto status = execute_insert(db, {describe_table(db, std::type_identity<T>{}), write, read_key});
    if (!status)
        return std::unexpected(std::move(status.error()));
    if (!key)
        return std::unexpected(error{-1, -1, "backend returned no key", "insert"});
    return std::move(*key);
}

/// Load one owning record by key. An empty optional means no match. A failed result carries an error.
template<crud_entity T, class DB, class K>
    requires detail::lookup_key<T, K>
[[nodiscard]] result<std::optional<T>> find(DB& db, const K& key)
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
    auto status = execute_find(db, {describe_table(db, std::type_identity<T>{}), write_key, read});
    if (!status)
        return std::unexpected(std::move(status.error()));
    return found;
}

/// Materialize all records in unspecified order. Use an ordered SELECT for stable pagination.
template<crud_entity T, class DB>
[[nodiscard]] result<std::vector<T>> list(DB& db)
{
    std::vector<T> rows;
    auto read = [&](const auto& row) -> result<void> {
        auto value = read_record<T>(row);
        if (!value)
            return std::unexpected(std::move(value.error()));
        rows.push_back(std::move(*value));
        return {};
    };
    auto status = execute_list(db, {describe_table(db, std::type_identity<T>{}), read});
    if (!status)
        return std::unexpected(std::move(status.error()));
    return rows;
}

/// Write all persisted non-key members by primary key and return the affected row count.
template<crud_entity T, class DB>
    requires (entity_descriptor<T>::columns.size() > 1)
[[nodiscard]] result<std::int64_t> update(DB& db, const T& object)
{
    auto write = detail::record_writer<true>(object);
    return execute_update(db, {describe_table(db, std::type_identity<T>{}), write});
}

/// Delete by key and return the affected row count. Zero is a successful miss.
template<crud_entity T, class DB, class K>
    requires detail::lookup_key<T, K>
[[nodiscard]] result<std::int64_t> erase(DB& db, const K& key)
{
    auto write_key = detail::key_writer<T>(key);
    return execute_erase(db, {describe_table(db, std::type_identity<T>{}), write_key});
}

} // namespace refql
