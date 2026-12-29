#ifndef REFQL_SQL_WINDOW_H
#define REFQL_SQL_WINDOW_H

#include <exception>
#include <algorithm>
#include <refql/query/description.hpp>
#include <refql/refql.hpp>
#include "builder.hpp"

namespace refql::sql {

inline std::string_view function_name(window_kind kind)
{
    using enum window_kind;
    switch (kind) {
    case row_number: return "ROW_NUMBER";
    case rank: return "RANK";
    case dense_rank: return "DENSE_RANK";
    case percent_rank: return "PERCENT_RANK";
    case cume_dist: return "CUME_DIST";
    case ntile: return "NTILE";
    case lag: return "LAG";
    case lead: return "LEAD";
    case first_value: return "FIRST_VALUE";
    case last_value: return "LAST_VALUE";
    case nth_value: return "NTH_VALUE";
    default: return {};
    }
}

inline bool valid_window(projection_term t, window_description w, auto valid)
{
    using enum window_kind;
    if (t.arithmetic.operation == arithmetic_op::expression) {
        if (t.window != aggregate && (t.window < lag || function_name(t.window).empty()))
            return false;
    } else if (t.arithmetic.operation != arithmetic_op::none)
        return false;
    else if (t.window == aggregate) {
        if (t.aggregate == aggregate_kind::none || t.aggregate == aggregate_kind::count_distinct
            || (t.aggregate != aggregate_kind::count_rows && !valid(t.column)))
            return false;
    } else if (function_name(t.window).empty() || t.aggregate != aggregate_kind::none
               || (t.window >= lag && !valid(t.column)))
        return false;
    std::size_t next = 0;
    auto allowed = [&](column_ref c) {
        return c.source_index == std::dynamic_extent ? c.field_index == next++ : valid(c);
    };
    for (auto key : w.partition)
        if (!allowed(key) || std::ranges::count(w.partition, key) != 1) REFQL_UNLIKELY
            return false;
    for (auto order : w.ordering)
        if (order.aggregate != aggregate_kind::none || !allowed(order.column)
            || (order.direction != sort_direction::ascending && order.direction != sort_direction::descending)) REFQL_UNLIKELY
            return false;

    if (next != w.expressions.size()) return false;
    if (w.first == frame_edge::unspecified)
        return w.last == frame_edge::unspecified;
    return (t.window == aggregate || t.window >= first_value)
        && w.first >= frame_edge::unbounded_preceding && w.first <= frame_edge::following
        && w.last >= frame_edge::preceding && w.last <= frame_edge::unbounded_following && w.first <= w.last;
}

inline std::size_t value_parameters(value_description nodes)
{
    return nodes.parameters();
}

inline std::size_t projection_slots(select_description query)
{
    std::size_t count = 0;
    for (auto term : query.projection)
        count += term.arithmetic.parameter + has_argument(term.window);
    for (const auto& nodes : query.expressions)
        count += value_parameters(nodes);
    for (const auto& test : query.projected_counts)
        count += test.parameters();
    for (auto w : query.windows) {
        count += has_offset(w.first) + has_offset(w.last);
        for (const auto& expr : w.expressions) count += expr.parameters();
    }
    return count;
}

inline void append_window_function(builder& sql, projection_term t, char prefix, std::size_t& slot, auto column)
{
    sql.append(function_name(t.window)).append("(");
    if (t.window >= window_kind::lag)
        column(t.column);
    if (has_argument(t.window)) {
        if (t.window != window_kind::ntile)
            sql.append(", ");
        sql.parameter(prefix, ++slot);
        // Bind all offsets as int64. These PostgreSQL functions take int4.
        if (prefix == '$')
            sql.append("::bigint::integer");
    }
    sql.append(")");
}

inline void append_over(builder& sql, window_description w, char prefix, std::size_t& slot,
                        auto column, auto ordering)
{
    sql.append(" OVER (");
    bool first = true;
    for (auto key : w.partition) {
        sql.append(first ? "PARTITION BY " : ", ");
        first = false;
        column(key);
    }
    if (!first && !w.ordering.empty())
        sql.append(" ");
    first = true;
    for (auto sort : w.ordering) {
        sql.append(first ? "ORDER BY " : ", ");
        first = false;
        column(sort.column);
        ordering(sql, sort);
    }
    if (w.first != frame_edge::unspecified) {
        auto edge = [&](frame_edge e) {
            using enum frame_edge;
            switch (e) {
            case unbounded_preceding: sql.append("UNBOUNDED PRECEDING"); break;
            case unbounded_following: sql.append("UNBOUNDED FOLLOWING"); break;
            case current_row: sql.append("CURRENT ROW"); break;
            case preceding: case following:
                sql.parameter(prefix, ++slot).append(e == preceding ? " PRECEDING" : " FOLLOWING");
                break;
            default: std::terminate();
            }
        };
        sql.append(" ROWS BETWEEN ");
        edge(w.first);
        sql.append(" AND ");
        edge(w.last);
    }
    sql.append(")");
}

} // namespace refql::sql

#endif // REFQL_SQL_WINDOW_H
