#ifndef REFQL_SQL_INSERT_H
#define REFQL_SQL_INSERT_H

#include <refql/operations.hpp>
#include "contains.hpp"
#include "builder.hpp"

namespace refql::sql {

inline bool append_returning(builder& sql, table_metadata table, std::span<const projection_term> fields)
{
    for (std::size_t i = 0; i < fields.size(); ++i) {
        auto term = fields[i];
        if (term.window != window_kind::none || term.aggregate != aggregate_kind::none
            || term.arithmetic.operation != arithmetic_op::none
            || term.column.source_index || term.column.field_index >= table.columns.size())
            return false;
        sql.append(i ? ", " : " RETURNING ").identifier(table.columns[term.column.field_index].name);
    }
    return true;
}

inline result<std::string> insert_sql(insert_description query, std::string_view schema, char prefix,
                                      auto render_select)
{
    auto fail = [](const char* reason) { return refql::unexpected(error{-1, -1, reason, "insert"}); };
    const auto columns = query.table.columns;
    const auto targets = query.columns;
    builder sql(100 + 50 * targets.size());
    sql.append("INSERT INTO ").append(schema).identifier(query.table.name).append(" AS dest");
    for (std::size_t i = 0; i < targets.size(); ++i) {
        auto index = targets[i];
        if (index >= columns.size() || columns[index].generated || sql::contains(targets.first(i), index))
            return fail("invalid insert column");
        sql.append(i ? ", " : " (").identifier(columns[index].name);
    }
    if (targets.empty()) {
        if (query.source)
            return fail("no insert columns");
        sql.append(" DEFAULT VALUES");
    } else if (query.source) {
        auto select = render_select(*query.source);
        if (!select)
            return refql::unexpected(std::move(select.error()));
        sql.append(") ").append(*select);
    } else {
        sql.append(") VALUES (");
        for (std::size_t i = 0; i < targets.size(); ++i) {
            if (i)
                sql.append(", ");
            sql.parameter(prefix, i + 1);
        }
        sql.append(")");
    }
    if (query.conflict != std::dynamic_extent || !query.conflict_columns.empty()) {
        auto keys = query.conflict_columns;
        if (keys.empty()) {
            auto key = query.conflict;
            if (key >= columns.size() || !(columns[key].unique
                || (columns[key].primary_key && query.table.key().size() == 1)))
                return fail("conflict target must be a supplied primary or unique key");
            keys = {&query.conflict, 1};
        } else if (query.conflict != std::dynamic_extent || query.table.conflict_group(keys).empty()) {
            return fail("invalid composite conflict target");
        }
        for (auto key : keys) {
            if (!sql::contains(targets, key))
                return fail("missing conflict column");
            sql.append(key == keys.front() ? " ON CONFLICT (" : ", ").identifier(columns[key].name);
        }
        sql.append(") DO ");
        bool update = false;
        for (auto index : targets) {
            if (query.ignore || sql::contains(keys, index) || columns[index].primary_key)
                continue;
            auto name = columns[index].name;
            sql.append(update ? ", " : "UPDATE SET ").identifier(name).append(" = excluded.").identifier(name);
            update = true;
        }
        if (!update)
            sql.append("NOTHING");
    }
    if (!append_returning(sql, query.table, query.returning))
        return fail("invalid RETURNING column");
    return std::move(sql).finish();
}

} // namespace refql::sql

#endif // REFQL_SQL_INSERT_H
