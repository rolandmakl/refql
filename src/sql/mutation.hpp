#ifndef REFQL_SQL_MUTATION_H
#define REFQL_SQL_MUTATION_H

#include <refql/operations.hpp>
#include "contains.hpp"
#include "select.hpp"
#include "insert.hpp"

namespace refql::sql {

inline result<std::string> mutation_sql(ast::mutation_statement query, std::string_view schema,
                                        char prefix, std::size_t maximum, int invalid, int too_big,
                                        sqlite_json_support support = {})
{
    const bool update = query.kind == crud_operation::update;
    auto fail = [&](const char* message) {
        return refql::unexpected(error{invalid, invalid, message, update ? "update" : "erase"});
    };
    if (!update && query.kind != crud_operation::erase)
        return fail("invalid mutation kind");
    if (update == query.assignments.empty())
        return fail("invalid assignment list");
    if (query.predicate.empty() != query.all_rows)
        return fail("specify either a predicate or all_rows");
    builder sql(64 + 24 * query.assignments.size() + predicate_size(query.predicate), support);
    sql.append(update ? "UPDATE " : "DELETE FROM ").append(schema).identifier(query.table.name).append(" AS t");
    std::size_t slot = 0;
    if (auto ok = append_change(sql, query, schema, prefix, slot, maximum, invalid, too_big); !ok)
        return refql::unexpected(std::move(ok.error()));
    if (auto ok = append_returning(sql, query, schema, prefix, slot, maximum, invalid, too_big); !ok)
        return refql::unexpected(std::move(ok.error()));
    return std::move(sql).finish();
}

} // namespace refql::sql

#endif // REFQL_SQL_MUTATION_H
