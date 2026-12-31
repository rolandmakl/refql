#ifndef REFQL_SQL_ASSIGNMENT_H
#define REFQL_SQL_ASSIGNMENT_H

#include <refql/operations.hpp>
#include "contains.hpp"
#include "select.hpp"

namespace refql::sql {

// UPDATE and the conflict branch of INSERT share expression validation,
// assignment order and predicate binding. INSERT has already bound the row.
inline result<void> append_change(builder& sql, ast::mutation_statement query, std::string_view schema,
                                  char prefix, std::size_t& slot, std::size_t maximum, int invalid, int too_big,
                                  std::span<const std::size_t> keys = {})
{
    const char* operation = sql.conflict ? "upsert" : query.kind == crud_operation::update ? "update" : "erase";
    auto fail = [&](const char* message) {
        return refql::unexpected(error{invalid, invalid, message, operation});
    };
    if (!query.inputs.empty() && query.inputs.size() != query.assignments.size())
        return fail("invalid assignment input count");
    auto bound = slot + query.assignments.size() - std::ranges::count_if(query.inputs, [](auto c) {
        return c.operation != assignment_kind::parameter;
    });
    for (const auto& program : query.assignment_expressions)
        bound += program.parameters();
    if (bound > maximum)
        return refql::unexpected(error{too_big, too_big, "too many assignments", operation});

    const ast::source rows[]{{query.table}, {query.table}};
    ast::select_statement filter{};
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
        if (query.inputs.empty() || query.inputs[i].operation == assignment_kind::parameter) {
            sql.parameter(prefix, ++slot);
        } else if (query.inputs[i].operation == assignment_kind::column && sql.conflict) {
            const auto field = query.inputs[i].column;
            if (field.source_index >= filter.sources.size() || field.field_index >= query.table.columns.size())
                return fail("invalid conflict column");
            append_column(sql, filter.sources, field);
        } else if (query.inputs[i].operation == assignment_kind::expression) {
            auto child = query.inputs[i].expression_index;
            if (child != expression++ || child >= query.assignment_expressions.size())
                return fail("invalid assignment expression");
            const auto& shape = query.assignment_expressions[child];
            if (auto ok = validate_scalar(shape, filter.sources, query.inputs[i].domain,
                                          maximum - slot, invalid, too_big, {}, sql.conflict); !ok)
                return refql::unexpected(std::move(ok.error()));
            append_scalar(sql, shape.expression(), filter.sources, schema, prefix, slot);
        } else {
            return fail("invalid assignment input");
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
