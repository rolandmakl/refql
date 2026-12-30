#ifndef REFQL_SQL_ASSIGNMENT_H
#define REFQL_SQL_ASSIGNMENT_H

#include <refql/operations.hpp>
#include "contains.hpp"
#include "select.hpp"

namespace refql::sql {

// UPDATE and the conflict branch of INSERT share expression validation,
// assignment order and predicate binding. INSERT has already bound the row.
inline result<void> append_change(builder& sql, mutation_description query, std::string_view schema,
                                  char prefix, std::size_t& slot, std::size_t maximum, int invalid, int too_big,
                                  std::span<const std::size_t> keys = {})
{
    const char* operation = sql.conflict ? "upsert" : query.kind == crud_operation::update ? "update" : "erase";
    auto fail = [&](const char* message) {
        return refql::unexpected(error{invalid, invalid, message, operation});
    };
    if (!query.calculations.empty() && query.calculations.size() != query.assignments.size())
        return fail("invalid calculation count");
    auto bound = slot + query.assignments.size() - std::ranges::count_if(query.calculations, [](auto c) {
        return c.operation != arithmetic_op::none && !c.parameter;
    });
    for (const auto& program : query.assignment_expressions)
        bound += program.parameters();
    if (bound > maximum)
        return refql::unexpected(error{too_big, too_big, "too many assignments", operation});

    const source_description rows[]{{query.table}, {query.table}};
    select_description filter{};
    filter.sources = {rows, sql.conflict ? 2u : 1u};
    filter.predicate = query.predicate;
    filter.relationships = query.relationships;
    if (auto status = validate(filter, maximum - bound, invalid, too_big, sql.conflict); !status) {
        status.error().operation = operation;
        return refql::unexpected(std::move(status.error()));
    }

    std::size_t expression = 0;
    for (std::size_t i = 0; i < query.assignments.size(); ++i) {
        auto index = query.assignments[i];
        if (index >= query.table.columns.size() || query.table.columns[index].primary_key
            || query.table.columns[index].generated || sql::contains(keys, index)
            || sql::contains(query.assignments.first(i), index))
            return fail("invalid or duplicate assignment");
        sql.append(i ? ", " : " SET ");
        sql.identifier(query.table.columns[index].name).append(" = ");
        if (query.calculations.empty() || query.calculations[i].operation == arithmetic_op::none) {
            sql.parameter(prefix, ++slot);
        } else if (query.calculations[i].operation == arithmetic_op::column && sql.conflict) {
            const auto field = query.calculations[i].left;
            if (field.source_index >= filter.sources.size() || field.field_index >= query.table.columns.size())
                return fail("invalid conflict column");
            append_column(sql, filter.sources, field);
        } else if (query.calculations[i].operation == arithmetic_op::expression) {
            if (expression >= query.assignment_expressions.size()) return fail("missing assignment expression");
            const auto& shape = query.assignment_expressions[expression++];
            if (auto ok = validate_scalar(shape, filter.sources, query.calculations[i].domain,
                                          maximum - slot, invalid, too_big, {}, sql.conflict); !ok)
                return refql::unexpected(std::move(ok.error()));
            append_scalar(sql, shape.expression(), filter.sources, schema, prefix, slot);
        } else {
            auto c = query.calculations[i];
            if (!valid_calculation(c, [&](column_ref field) {
                    return field.source_index < filter.sources.size() && field.field_index < query.table.columns.size();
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
    return {};
}

} // namespace refql::sql

#endif // REFQL_SQL_ASSIGNMENT_H
