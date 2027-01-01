#ifndef REFQL_SQL_INSERT_H
#define REFQL_SQL_INSERT_H

#include <refql/operations.hpp>
#include "assignment.hpp"
#include "combination.hpp"

namespace refql::sql {

inline bool row_local(const ast::condition& program, unsigned depth = 0)
{
    if (depth >= 128 || !program.correlation.empty()) return false;
    for (const auto& child : program.nested)
        if (!row_local(child, depth + 1)) return false;
    return true;
}

inline result<void> append_returning(builder& sql, const auto& query, std::string_view schema,
                                     char prefix, std::size_t slot, std::size_t maximum, int invalid, int too_big)
{
    auto fail = [&](const char* reason) { return refql::unexpected(error{invalid, invalid, reason, "returning"}); };
    if (slot > maximum)
        return refql::unexpected(error{too_big, too_big, "parameter limit exceeded", "returning"});
    const ast::source root{query.table};
    std::size_t index = 0;
    bool first = true;
    for (auto term : query.returning) {
        if (term.window != window_kind::none || term.aggregate != aggregate_kind::none || term.related_count)
            return fail("expected a row-local RETURNING expression");
        sql.append(first ? " RETURNING " : ", ");
        first = false;
        if (!term.computed()) {
            if (term.column.source_index || term.column.field_index >= query.table.columns.size())
                return fail("invalid RETURNING column");
            sql.identifier(query.table.columns[term.column.field_index].name);
            continue;
        }
        if (term.value_index != index++ || term.value_index >= query.returning_expressions.size()) return fail("missing RETURNING expression");
        const auto& shape = query.returning_expressions[term.value_index];
        // SQLite does not expose the target alias here. Keep subqueries
        // out of RETURNING so an inner column can never shadow the target.
        for (const auto& test : shape.conditions)
            if (!row_local(test)) return fail("subqueries are unsupported in RETURNING");
        if (auto ok = validate_scalar(shape, {&root, 1}, term.domain, maximum - slot, invalid, too_big); !ok)
            return ok;
        append_scalar(sql, shape, {&root, 1}, schema, prefix, slot, true);
    }
    if (index != query.returning_expressions.size()) return fail("unused RETURNING expression");
    return {};
}

inline result<std::string> insert_sql(ast::insert_statement query, std::string_view schema, char prefix,
                                      std::size_t maximum, auto render_select)
{
    auto fail = [](const char* reason) { return refql::unexpected(error{-1, -1, reason, "insert"}); };
    const auto columns = query.table.columns;
    const auto targets = query.columns;
    builder sql(100 + 50 * targets.size());
    sql.append("INSERT INTO ").append(schema).identifier(query.table.name).append(" AS dest");
    for (std::size_t i = 0; i < targets.size(); ++i) {
        auto index = targets[i];
        if (index >= columns.size() || !columns[index].insertable() || sql::contains(targets.first(i), index))
            return fail("invalid insert column");
        sql.append(i ? ", " : " (").identifier(columns[index].name);
    }
    if (targets.size() < columns.size())
        for (std::size_t i = 0; i < columns.size(); ++i)
            if (columns[i].required() && !sql::contains(targets, i))
                return fail("missing required insert column");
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
    auto slots = query.source ? parameter_count(*query.source) : targets.size();
    if (query.on_conflict && (query.ignore || query.source ||
        (query.conflict == std::dynamic_extent && query.conflict_columns.empty())))
        return fail("conflict updates require a record upsert");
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
        auto action = query.on_conflict;
        bool update = action && !action->assignments.empty();
        if (update) {
            sql.append("UPDATE");
        } else if (!query.ignore) {
            for (auto index : targets) {
                if (sql::contains(keys, index) || columns[index].primary_key)
                    continue;
                auto name = columns[index].name;
                sql.append(update ? ", " : "UPDATE SET ").identifier(name).append(" = excluded.").identifier(name);
                update = true;
            }
        }
        if (action) {
            if (!update || action->kind != crud_operation::update || action->predicate.empty() != action->all_rows
                || !action->returning.empty() || !action->returning_expressions.empty())
                return fail("invalid conflict update");
            auto change = *action;
            change.table = query.table;
            sql.conflict = true;
            if (auto ok = append_change(sql, change, schema, prefix, slots, maximum, -1, -1, keys); !ok)
                return refql::unexpected(std::move(ok.error()));
            sql.conflict = false;
        }
        if (!update)
            sql.append("NOTHING");
    }
    if (auto ok = append_returning(sql, query, schema, prefix, slots, maximum, -1, -1); !ok)
        return refql::unexpected(std::move(ok.error()));
    return std::move(sql).finish();
}

} // namespace refql::sql

#endif // REFQL_SQL_INSERT_H
