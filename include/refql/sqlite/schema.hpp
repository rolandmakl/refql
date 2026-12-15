#pragma once

#include <algorithm>
#include <array>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <refql/sqlite/connection.hpp>
#include <refql/sqlite/mapping.hpp>

namespace refql::sqlite {

namespace detail {

inline std::string quote_identifier(std::string_view name)
{
    std::string sql = "\"";
    for (char c : name) {
        if (c == '"')
            sql += '"';
        sql += c;
    }
    sql += '"';
    return sql;
}

constexpr std::string_view action_sql(referential_action action)
{
    switch (action) {
    case referential_action::none:   return "NO ACTION";
    case referential_action::restrict:    return "RESTRICT";
    case referential_action::cascade:     return "CASCADE";
    case referential_action::set_null:    return "SET NULL";
    case referential_action::set_default: return "SET DEFAULT";
    }
    std::unreachable();
}

template<class T>
consteval std::string_view sql_type(bool primary_key)
{
    constexpr auto storage = codec<T>::storage;

    // The exact spelling INTEGER PRIMARY KEY would alias SQLite's rowid.
    if constexpr (storage == storage_class::integer)
        return primary_key ? "INT" : "INTEGER";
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
        types[i] = sql_type<type>(descriptor::columns[i].primary_key);
        ++i;
    }
    return types;
}

template<class T>
consteval std::string_view checked_table_name()
{
    using descriptor = entity_descriptor<T>;
    constexpr auto name = descriptor::table_name;
    static_assert(!name.empty(), "refql: anonymous record requires a table name");

    static_assert(!std::ranges::equal(name.substr(0, 7), std::string_view("sqlite_"), {},
                                      detail::fold_ascii, detail::fold_ascii),
                  "refql: SQLite reserves table names starting with sqlite_");

    return name;
}

} // namespace detail

template<mappable_record T>
[[nodiscard]] std::vector<std::string> schema_sql()
{
    using descriptor = entity_descriptor<T>;
    constexpr auto name = detail::checked_table_name<T>();
    constexpr auto types = detail::column_types<T>();
    const auto table_sql = detail::quote_identifier(name);
    std::vector<std::string> statements{"CREATE TABLE " + table_sql + " ("};
    for (std::size_t i = 0; i < descriptor::columns.size(); ++i) {
        const auto& column = descriptor::columns[i];
        const auto quoted = detail::quote_identifier(column.name);
        auto& sql = statements.front();
        if (i != 0)
            sql += ", ";
        sql += quoted + " ";
        sql += types[i];
        if (!column.nullable)
            sql += " NOT NULL";
        if (column.primary_key)
            sql += " PRIMARY KEY";
        if (column.unique)
            sql += " UNIQUE";
        if (const auto& fk = column.reference) {
            sql += " REFERENCES " + detail::quote_identifier(fk->table)
                   + " (" + detail::quote_identifier(fk->column) + ")";
            sql += " ON DELETE ";
            sql += detail::action_sql(fk->on_delete);
            sql += " ON UPDATE ";
            sql += detail::action_sql(fk->on_update);
        }
        if (column.indexed) {
            auto index = "refql_" + std::to_string(name.size()) + "_" + std::string(name)
                         + "_" + std::string(column.name);
            statements.push_back("CREATE INDEX " + detail::quote_identifier(index)
                                 + " ON " + table_sql + " (" + quoted + ")");
        }
    }
    statements.front() += ")";
    return statements;
}

template<mappable_record T>
[[nodiscard]] result<void> create_table(connection& db)
{
    for (const auto& sql : schema_sql<T>()) {
        auto result = db.execute(sql);
        if (!result)
            return result;
    }
    return {};
}

enum class validation_mode
{
    exact,
    compatible,
};

enum class schema_issue_kind
{
    missing_table,
    missing_column,
    unexpected_column,
    type_mismatch,
    nullability_mismatch,
    primary_key_mismatch,
    unique_mismatch,
    missing_index,
    unexpected_index,
    foreign_key_mismatch,
    enforcement_disabled,
    unsupported_definition,
};

struct schema_issue
{
    schema_issue_kind kind;
    std::string column;
    std::string expected;
    std::string actual;
};

struct schema_report
{
    std::string table;
    std::vector<schema_issue> issues;

    [[nodiscard]] bool valid() const noexcept { return issues.empty(); }
};

namespace detail {

result<schema_report> inspect_table(connection& db, std::string_view table,
                                    std::span<const column_metadata> columns,
                                    std::span<const std::string_view> types,
                                    validation_mode mode);

} // namespace detail

// Inspect main without creating or changing any objects. Drift is a report,
// while an inability to read the schema is an operation error.
template<mappable_record T>
[[nodiscard]] result<schema_report> validate_table(connection& db,
                                                    validation_mode mode = validation_mode::exact)
{
    constexpr auto types = detail::column_types<T>();
    return detail::inspect_table(db, detail::checked_table_name<T>(),
                                 entity_descriptor<T>::columns, types, mode);
}

} // namespace refql::sqlite
