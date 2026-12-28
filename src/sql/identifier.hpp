#ifndef REFQL_SQL_IDENTIFIER_H
#define REFQL_SQL_IDENTIFIER_H

#include <exception>
#include <string>
#include <string_view>
#include <utility>

#include <refql/metadata.hpp>
#include "builder.hpp"

namespace refql::sql {

inline std::string quote_identifier(std::string_view name)
{
    builder sql(name.size() + 2);
    sql.identifier(name);
    return std::move(sql).finish();
}

inline std::string index_columns(table_metadata table, index_metadata index, bool explicit_nulls = false)
{
    builder text(32 * index.columns.size());
    text.append("(");
    for (std::size_t i = 0; i < index.columns.size(); ++i) {
        if (i)
            text.append(", ");
        auto& column = table.columns[index.columns[i]];
        text.identifier(column.name);
        if (index.order(i) != index_order::native) {
            const bool desc = index.order(i) == index_order::descending;
            text.append(desc ? " DESC" : " ASC");
            if (explicit_nulls && column.nullable)
                text.append(desc ? " NULLS LAST" : " NULLS FIRST");
        }
    }
    text.append(")");
    return std::move(text).finish();
}

constexpr std::string_view action_sql(referential_action action)
{
    switch (action) {
    case referential_action::none:        return "NO ACTION";
    case referential_action::restrict:    return "RESTRICT";
    case referential_action::cascade:     return "CASCADE";
    case referential_action::set_null:    return "SET NULL";
    case referential_action::set_default: return "SET DEFAULT";
    }
    std::terminate();
}

inline void append_constraints(std::string& sql, table_metadata table, std::string_view prefix = {})
{
    if (table.key().size() > 1)
        sql += ", PRIMARY KEY " + index_columns(table, {table.key()});
    for (auto key : table.unique_keys)
        sql += ", UNIQUE " + index_columns(table, {key.columns});
    for (auto relation : table.relationships) {
        if (relation.logical)
            continue;
        sql += ", FOREIGN KEY " + index_columns(table, {relation.columns}) + " REFERENCES ";
        sql += prefix;
        sql += quote_identifier(relation.table);
        for (std::size_t i = 0; i < relation.targets.size(); ++i)
            sql += (i ? ", " : " (") + quote_identifier(relation.targets[i]);
        sql += ") ON DELETE ";
        sql += action_sql(relation.on_delete);
        sql += " ON UPDATE ";
        sql += action_sql(relation.on_update);
    }
}

} // namespace refql::sql

#endif // REFQL_SQL_IDENTIFIER_H
