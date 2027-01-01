#ifndef REFQL_POSTGRES_SCHEMA_H
#define REFQL_POSTGRES_SCHEMA_H

#include <refql/postgres/mapping.hpp>
#include <refql/postgres/operations.hpp>
#include <refql/schema.hpp>

#include <refql/reflection/column_expression.hpp>
#include <refql/reflection/schema_definition.hpp>

namespace refql::postgres {

namespace detail {

template<mappable_record T>
consteval auto types_for()
{
    using descriptor = entity_descriptor<T>;
    static_assert(!descriptor::table_name.empty() && descriptor::table_name.size() <= 63,
                  "refql: PostgreSQL table names must contain 1 to 63 bytes");
    static_assert(std::ranges::all_of(descriptor::columns, [](const auto& c) {
        return !c.reference || (c.reference->table.size() <= 63 && c.reference->column.size() <= 63);
    }), "refql: PostgreSQL foreign key identifiers exceed 63 bytes");
    static_assert(std::ranges::all_of(descriptor::composite_indexes, [](auto index) {
        return index.columns.size() <= 32;
    }), "refql: PostgreSQL supports at most 32 index columns");
    static_assert(descriptor::key_columns.size() <= 32
        && std::ranges::all_of(descriptor::unique_keys, [](auto key) { return key.columns.size() <= 32; }),
        "refql: PostgreSQL supports at most 32 key columns");
    static_assert(std::ranges::all_of(descriptor::relationships, [](auto link) {
        return link.logical || (link.table.size() <= 63 && link.columns.size() <= 32
            && std::ranges::all_of(link.targets, [](std::string_view name) { return name.size() <= 63; }));
    }), "refql: invalid PostgreSQL composite foreign key");
    std::array<data_type, descriptor::members.size()> types{};
    std::size_t index = 0;
    template for (constexpr auto field : descriptor::members) {
        using member = [:std::meta::type_of(field):];
        types[index++] = codec<typename refql::detail::unwrap_optional<member>::type>::type;
    }
    return types;
}

template<mappable_record T>
constexpr table_definition definition()
{
    static constexpr auto types = types_for<T>();
    constexpr auto& objects = refql::detail::schema_objects<T>;
    return {entity_descriptor<T>::metadata, types, refql::detail::column_expressions<T>(), objects.first, objects.second};
}

std::vector<std::string> schema_statements(table_definition table, std::string_view prefix = "public.");

} // namespace detail

template<mappable_record T>
constexpr table_definition describe_table(connection&, std::type_identity<T>)
{
    return detail::definition<T>();
}

template<mappable_record T> requires table_entity<T>
[[nodiscard]] std::vector<std::string> schema_sql()
{
    return detail::schema_statements(detail::definition<T>());
}

template<mappable_record T> requires table_entity<T>
[[nodiscard]] std::vector<std::string> schema_sql(const connection& db)
{
    return detail::schema_statements(detail::definition<T>(), db.schema_prefix());
}

[[nodiscard]] result<std::vector<std::string>> execute_list_relations(connection&, relation_kind);
[[nodiscard]] result<std::optional<relation_kind>> execute_relation_kind(connection&, std::string_view);
[[nodiscard]] result<std::vector<inspected_column>> execute_inspect_columns(connection&, std::string_view);
[[nodiscard]] result<std::vector<inspected_check>> execute_inspect_checks(connection&, std::string_view);
[[nodiscard]] result<std::vector<inspected_index>> execute_inspect_indexes(connection&, std::string_view);
[[nodiscard]] result<std::vector<inspected_foreign_key>> execute_inspect_foreign_keys(connection&, std::string_view);
[[nodiscard]] result<schema_report> execute_validate_view(connection&, table_definition, validation_mode);
[[nodiscard]] result<void> execute_create_table(connection&, table_definition);
[[nodiscard]] result<schema_report> execute_validate_table(connection&, table_definition, validation_mode);

} // namespace refql::postgres

#endif // REFQL_POSTGRES_SCHEMA_H
