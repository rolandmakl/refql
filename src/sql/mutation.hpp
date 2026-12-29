#ifndef REFQL_SQL_MUTATION_H
#define REFQL_SQL_MUTATION_H

#include <refql/operations.hpp>
#include "contains.hpp"
#include "select.hpp"
#include "insert.hpp"

namespace refql::sql {

inline result<std::string> mutation_sql(mutation_description query, std::string_view schema,
                                        char prefix, std::size_t maximum, int invalid, int too_big)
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
    if (!query.calculations.empty() && query.calculations.size() != query.assignments.size())
        return fail("invalid calculation count");
    auto bound = query.assignments.size() - std::ranges::count_if(query.calculations, [](auto c) {
        return c.operation != arithmetic_op::none && !c.parameter;
    });
    for (const auto& program : query.assignment_expressions)
        bound += program.parameters();
    if (bound > maximum)
        return refql::unexpected(error{too_big, too_big, "too many assignments", "update"});

    const source_description root{query.table};
    select_description filter{};
    filter.sources = {&root, 1};
    filter.predicate = query.predicate;
    filter.relationships = query.relationships;
    if (auto status = validate(filter, maximum - bound, invalid, too_big); !status) {
        status.error().operation = update ? "update" : "erase";
        return refql::unexpected(std::move(status.error()));
    }

    builder sql(64 + 24 * query.assignments.size() + predicate_size(query.predicate));
    sql.append(update ? "UPDATE " : "DELETE FROM ").append(schema).identifier(query.table.name).append(" AS t");
    std::size_t slot = 0, expression = 0;
    for (std::size_t i = 0; i < query.assignments.size(); ++i) {
        auto index = query.assignments[i];
        if (index >= query.table.columns.size() || query.table.columns[index].primary_key
            || query.table.columns[index].generated || sql::contains(query.assignments.first(i), index))
            return fail("invalid or duplicate assignment");
        sql.append(i ? ", " : " SET ");
        sql.identifier(query.table.columns[index].name).append(" = ");
        if (query.calculations.empty() || query.calculations[i].operation == arithmetic_op::none) {
            sql.parameter(prefix, ++slot);
        } else if (query.calculations[i].operation == arithmetic_op::expression) {
            if (expression >= query.assignment_expressions.size()) return fail("missing assignment expression");
            const auto& shape = query.assignment_expressions[expression++];
            if (auto ok = validate_scalar(shape, filter.sources, query.calculations[i].domain,
                                          maximum - slot, invalid, too_big); !ok)
                return refql::unexpected(std::move(ok.error()));
            append_scalar(sql, shape.expression(), filter.sources, schema, prefix, slot);
        } else {
            auto c = query.calculations[i];
            if (!valid_calculation(c, [&](column_ref field) {
                    return field.source_index == 0 && field.field_index < query.table.columns.size();
                }))
                return fail("invalid computed assignment");
            append_calculation(sql, filter.sources, c, prefix, slot);
        }
    }
    if (expression != query.assignment_expressions.size()) return fail("unused assignment expression");
    if (!query.all_rows) {
        sql.append(" WHERE ");
        append_predicate(sql, query.predicate, slot, prefix, [&](projection_term term) {
            append_column(sql, filter.sources, term.column);
        }, {}, filter.sources, filter.relationships, schema);
    }
    if (auto ok = append_returning(sql, query, schema, prefix, slot, maximum, invalid, too_big); !ok)
        return refql::unexpected(std::move(ok.error()));
    return std::move(sql).finish();
}

} // namespace refql::sql

#endif // REFQL_SQL_MUTATION_H
