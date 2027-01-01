#ifndef REFQL_SQLITE_SCHEMA_H
#define REFQL_SQLITE_SCHEMA_H

#include <algorithm>
#include <array>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <refql/schema.hpp>
#include <refql/sqlite/operations.hpp>
#include <refql/sqlite/table_definition.hpp>
#include <refql/sqlite/mapping.hpp>

#include <refql/reflection/column_expression.hpp>
#include <refql/reflection/schema_definition.hpp>

namespace refql::sqlite {

using refql::create_table;
using refql::validate_table;
using refql::validate_schema;
using refql::validation_mode;
using refql::schema_issue_kind;
using refql::schema_issue;
using refql::schema_report;
using refql::schema_validation_report;

namespace detail {

template<class T>
consteval std::string_view sql_type(const column_metadata& column)
{
    constexpr auto storage = codec<T>::storage;

    // The exact spelling INTEGER PRIMARY KEY would alias SQLite's rowid.
    if constexpr (storage == storage_class::integer)
        return column.primary_key && !column.generated ? "INT" : "INTEGER";
    else if constexpr (storage == storage_class::real)
        return "REAL";
    else if constexpr (storage == storage_class::text)
        return "TEXT";
    else {
        static_assert(storage == storage_class::blob, "refql: unsupported SQLite storage class");
        return "BLOB";
    }
}

template<class T>
consteval auto column_types()
{
    using descriptor = entity_descriptor<T>;
    std::array<std::string_view, descriptor::members.size()> types{};
    std::size_t i = 0;
    template for (constexpr auto field : descriptor::members) {
        using type = [:std::meta::type_of(field):];
        types[i] = sql_type<type>(descriptor::columns[i]);
        ++i;
    }
    return types;
}

template<class T>
consteval void check_table_name()
{
    using descriptor = entity_descriptor<T>;
    constexpr auto name = descriptor::table_name;
    static_assert(!name.empty(), "refql: anonymous record requires a table name");

    static_assert(!std::ranges::equal(name.substr(0, 7), std::string_view("sqlite_"), {},
                                      detail::fold_ascii, detail::fold_ascii),
                  "refql: SQLite reserves table names starting with sqlite_");
}

template<mappable_record T>
constexpr table_definition definition()
{
    check_table_name<T>();
    static constexpr auto types = column_types<T>();
    constexpr auto& objects = refql::detail::schema_objects<T>;
    return {entity_descriptor<T>::metadata, types, refql::detail::column_expressions<T>(), objects.first, objects.second};
}

std::vector<std::string> schema_statements(table_definition table);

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

[[nodiscard]] result<std::vector<std::string>> execute_list_relations(connection&, relation_kind);
[[nodiscard]] result<std::optional<relation_kind>> execute_relation_kind(connection&, std::string_view);
[[nodiscard]] result<std::vector<inspected_column>> execute_inspect_columns(connection&, std::string_view);
[[nodiscard]] result<std::vector<inspected_check>> execute_inspect_checks(connection&, std::string_view);
[[nodiscard]] result<std::vector<inspected_index>> execute_inspect_indexes(connection&, std::string_view);
[[nodiscard]] result<std::vector<inspected_foreign_key>> execute_inspect_foreign_keys(connection&, std::string_view);
[[nodiscard]] result<schema_report> execute_validate_view(connection&, table_definition, validation_mode);
[[nodiscard]] result<void> execute_create_table(connection&, table_definition);
[[nodiscard]] result<schema_report> execute_validate_table(connection&, table_definition, validation_mode);

} // namespace refql::sqlite

#endif // REFQL_SQLITE_SCHEMA_H
