#pragma once

#include <refql/operations.hpp>
#include "select.hpp"

namespace refql::sql {

inline result<std::string> mutation_sql(mutation_description query, std::string target,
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

    auto sql = (update ? "UPDATE " : "DELETE FROM ") + target + " AS t";
    std::size_t slot = 0;
    for (auto index : query.assignments) {
        if (index >= query.table.columns.size() || query.table.columns[index].primary_key
            || query.table.columns[index].generated || std::ranges::contains(query.assignments.first(slot), index))
            return fail("invalid or duplicate assignment");
        sql += slot ? ", " : " SET ";
        sql += quote_identifier(query.table.columns[index].name) + " = " + prefix + std::to_string(++slot);
    }
    if (!query.all_rows) {
        sql += " WHERE ";
        append_predicate(sql, query.predicate, slot, prefix, [&](projection_term term) {
            return qualified(filter.sources, term.column);
        });
    }
    return sql;
}

} // namespace refql::sql
