#ifndef REFQL_SQL_MUTATION_H
#define REFQL_SQL_MUTATION_H

#include <refql/operations.hpp>
#include "select.hpp"

namespace refql::sql {

inline result<std::string> mutation_sql(mutation_description query, std::string_view schema,
                                        char prefix, std::size_t maximum, int invalid, int too_big)
{
    const bool update = query.kind == crud_operation::update;
    auto fail = [&](const char* message) {
        return std::unexpected(error{invalid, invalid, message, update ? "update" : "erase"});
    };
    if (!update && query.kind != crud_operation::erase)
        return fail("invalid mutation kind");
    if (update == query.assignments.empty())
        return fail("invalid assignment list");
    if (query.predicate.empty() != query.all_rows)
        return fail("specify either a predicate or all_rows");
    if (query.assignments.size() > maximum)
        return std::unexpected(error{too_big, too_big, "too many assignments", "update"});

    const source_description root{query.table};
    select_description filter{};
    filter.sources = {&root, 1};
    filter.predicate = query.predicate;
    if (auto status = validate(filter, maximum - query.assignments.size(), invalid, too_big); !status) {
        status.error().operation = update ? "update" : "erase";
        return std::unexpected(std::move(status.error()));
    }

    builder sql(64 + 24 * query.assignments.size() + predicate_size(query.predicate));
    sql.append(update ? "UPDATE " : "DELETE FROM ").append(schema).identifier(query.table.name).append(" AS t");
    std::size_t slot = 0;
    for (auto index : query.assignments) {
        if (index >= query.table.columns.size() || query.table.columns[index].primary_key
            || query.table.columns[index].generated || std::ranges::contains(query.assignments.first(slot), index))
            return fail("invalid or duplicate assignment");
        sql.append(slot ? ", " : " SET ");
        sql.identifier(query.table.columns[index].name).append(" = ").parameter(prefix, ++slot);
    }
    if (!query.all_rows) {
        sql.append(" WHERE ");
        append_predicate(sql, query.predicate, slot, prefix, [&](projection_term term) {
            append_column(sql, filter.sources, term.column);
        });
    }
    return std::move(sql).finish();
}

} // namespace refql::sql

#endif // REFQL_SQL_MUTATION_H
