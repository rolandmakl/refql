#ifndef REFQL_DESCRIPTION_H
#define REFQL_DESCRIPTION_H

#include <refql/sql/ast/statement.hpp>

namespace refql {

// Source compatibility for low-level ADL consumers. The aliases name
// the actual tree nodes and views, with no intermediate representation.
using source_description = sql::ast::source;
using column_ref = sql::ast::column_id;
using sql::ast::join_kind;
using sql::ast::aggregate_kind;
using sql::ast::aggregate_input;
using sql::ast::assignment_kind;
using sql::ast::value_operation;
using value_node = sql::ast::scalar_node;
using value_program = sql::ast::scalar_tree;
using relationship_condition = sql::ast::condition;
using value_description = sql::ast::scalar_view;
using sql::ast::assignment_input;
using sql::ast::window_kind;
using sql::ast::frame_edge;
using sql::ast::projection_term;
using sql::ast::expression_op;
using sql::ast::join_term;
using expression_node = sql::ast::predicate_node;
using sql::ast::predicate_tree;
using sql::ast::sort_direction;
using sql::ast::sort_term;
using window_description = sql::ast::window_spec;
using sql::ast::correlation_term;
using sql::ast::relationship_test;
using sql::ast::relationship_issue;
using query_combination = sql::ast::set_operation;
using select_description = sql::ast::select_statement;
using sql::ast::combination_kind;
using sql::ast::crud_operation;
using sql::ast::bulk_output;
using mutation_description = sql::ast::mutation_statement;
using insert_description = sql::ast::insert_statement;
using sql::ast::has_argument;
using sql::ast::has_offset;

namespace detail {

constexpr bool complete_key_order(table_metadata table, std::span<const sort_term> order)
{
    if (order.empty() || table.key().empty())
        return false;
    auto last = order.back().column.field_index;
    if (table.key().size() == 1)
        return last == table.key_index;
    if (last >= table.columns.size() || !table.columns[last].primary_key)
        return false;
    for (auto part : table.key()) {
        bool found = false;
        for (auto term : order)
            found |= term.column.field_index == part;
        if (!found)
            return false;
    }
    return true;
}

// The final key makes the ordering unique. A single strict row comparison
// is equivalent to the expanded predicate only under these conditions.
constexpr bool comparable_order(table_metadata table, std::span<const sort_term> order)
{
    if (order.size() < 2 || !complete_key_order(table, order))
        return false;
    for (auto term : order) {
        auto [source, field] = term.column;
        if (source != 0 || field >= table.columns.size() || table.columns[field].nullable
            || term.aggregate != aggregate_kind::none || term.direction != order.front().direction)
            return false;
    }
    return true;
}

// Match an index prefix in either scan direction. A native nullable
// ascending index only works where the database sorts NULLs first.
constexpr bool indexed_order(table_metadata table, std::span<const sort_term> order,
                             bool native_nulls_first = true)
{
    if (order.size() < 2 || order.size() > 32 || !complete_key_order(table, order)
        || table.key_index >= table.columns.size() || table.columns[table.key_index].nullable)
        return false;
    for (auto index : table.composite_indexes) {
        if (index.columns.size() < order.size())
            continue;
        bool reverse = false;
        std::size_t i = 0;
        for (auto term : order) {
            auto [source, field] = term.column;
            if (source || term.aggregate != aggregate_kind::none || field >= table.columns.size()
                || index.columns[i] != field || (!native_nulls_first && table.columns[field].nullable
                    && index.order(i) == index_order::native))
                break;
            bool inverted = (index.order(i) == index_order::descending)
                         != (term.direction == sort_direction::descending);
            if (i && reverse != inverted)
                break;
            reverse = inverted;
            ++i;
        }
        if (i == order.size())
            return true;
    }
    return false;
}

} // namespace detail

} // namespace refql

#endif // REFQL_DESCRIPTION_H
