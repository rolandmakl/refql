#ifndef REFQL_SQL_DECIMAL_H
#define REFQL_SQL_DECIMAL_H

#include <algorithm>
#include "temporal.hpp"

namespace refql::sql {

constexpr bool decimal_operation(ast::value_operation op)
{
    using enum ast::value_operation;
    return op >= decimal_add && op <= decimal_rescale;
}

constexpr bool valid_decimal(const ast::scalar_node& node, ast::aggregate_input a, ast::aggregate_input b)
{
    using enum ast::value_operation;
    using enum ast::aggregate_input;
    auto integral = [](auto d) { return d == i8 || d == i16 || d == i32 || d == i64; };
    if (!ast::decimal_domain(node.domain) || node.mode > rounding::half_even) return false;
    bool left = ast::decimal_domain(a), right = ast::decimal_domain(b);
    switch (node.operation) {
    case decimal_add: case decimal_subtract:
        return left && right && node.domain == std::max(a, b) && node.mode == rounding::exact;
    case decimal_multiply: return (left && (right || integral(b))) || (right && integral(a));
    case decimal_divide: return left && (right || integral(b));
    case decimal_rescale: return left;
    default: return false;
    }
}

inline void decimal_factor(builder& out, int shift)
{
    if (shift > 0) out.append(" * 1").append(std::string(shift, '0'));
}

// PostgreSQL div and mod work on exact numerics. Never round a quotient
// twice, even if a decimal expansion runs past PostgreSQL's division scale.
inline void append_ratio(builder& out, std::string_view n, std::string_view d, rounding mode)
{
    auto call = [&](std::string_view name) {
        out.append(name).append("(").append(n).append(",").append(d).append(")");
    };
    out.append("(");
    call("div");
    if (mode == rounding::exact) {
        out.append(" + CASE WHEN ");
        call("mod");
        out.append(" <> 0 THEN ('inexact decimal ' || (").append(n).append(")::text)::numeric ELSE 0 END");
    } else if (mode != rounding::toward_zero) {
        out.append(" + CASE WHEN ");
        if (mode == rounding::floor || mode == rounding::ceil) {
            out.append("sign(");
            call("mod");
            out.append(")*sign(").append(d).append(mode == rounding::floor ? ") < 0 THEN -1" : ") > 0 THEN 1");
        } else {
            auto compare = [&](std::string_view op) {
                out.append("abs(");
                call("mod");
                out.append(")*2 ").append(op).append(" abs(").append(d).append(")");
            };
            if (mode == rounding::half_even) {
                compare(">");
                out.append(" OR (");
                compare("=");
                out.append(" AND mod(");
                call("div");
                out.append(", 2) <> 0)");
            } else compare(">=");
            out.append(" THEN sign(").append(n).append(")*sign(").append(d).append(")");
        }
        out.append(" ELSE 0 END");
    }
    out.append(")::bigint");
}

// PostgreSQL can evaluate this uncorrelated check as an InitPlan. Use
// the actual relation's row type, including after a prepared replan.
// Keep it inside FILTER so empty and excluded inputs never demand it.
inline void append_decimal_filter(builder& out, std::string_view schema, const ast::source& source,
                                  std::size_t field, std::string_view filter)
{
    auto type = [&] {
        out.append("pg_typeof((NULL::").append(schema).identifier(source.table.name)
           .append(").").identifier(source.table.columns[field].name).append(")");
    };
    out.append(" FILTER (WHERE ");
    if (!filter.empty()) out.append("CASE WHEN ").append(filter).append(" THEN ");
    out.append("(SELECT CASE WHEN ");
    type();
    out.append(" = 'bigint'::regtype THEN TRUE ELSE ('refql invalid aggregate input of type ' || ");
    type();
    out.append("::text)::boolean END)");
    if (!filter.empty()) out.append(" ELSE FALSE END");
    out.append(")");
}

// Only a single field has the same NULL behavior as its unguarded
// column. Arithmetic, CASE and other computed inputs keep their checks.
inline const ast::column_id* decimal_field(const ast::condition& test)
{
    if (!test.reduction.computed()) return &test.reduction.column;
    const auto& input = test.nested.front().scalar;
    if (input.size() != 1 || input.front().operation != ast::value_operation::field) return nullptr;
    return &input.front().column;
}

inline void append_decimal_mean(builder& out, ast::projection_term term, std::string_view sum,
                                std::string_view count)
{
    auto shift = int(ast::decimal_scale(term.domain)) - int(ast::decimal_scale(term.input));
    auto pos = out.size();
    out.append("(").append(sum);
    decimal_factor(out, shift);
    out.append(")");
    auto n = out.take_suffix(pos);
    out.append("NULLIF(").append(count).append("::numeric");
    decimal_factor(out, -shift);
    out.append(",0)");
    auto d = out.take_suffix(pos);
    append_ratio(out, n, d, term.mode);
}

// A repeated scalar subquery creates distinct aggregate filters in the
// PostgreSQL planner. Name the two exact intermediates once and reference
// them from the outer rounding expression. No extra statement or CTE.
inline const ast::condition* projected_mean(const ast::select_statement& query, ast::projection_term term)
{
    if (term.aggregate != ast::aggregate_kind::average || !term.computed()) return nullptr;
    const auto& test = query.expressions[term.value_index].conditions.front();
    if (!ast::decimal_domain(test.reduction.input)) return nullptr;
    auto field = decimal_field(test);
    return field && !query.sources[field->source_index].cte ? &test : nullptr;
}

inline bool begin_decimal_projection(builder& out, const ast::select_statement& query)
{
    // Keep ordered queries at their original level. Each split mean adds
    // one target, so leave very wide lists within PostgreSQL's 1664 limit.
    if (query.expressions.empty() || !query.windows.empty() || !query.ordering.empty()
        || query.projection.size() > 1664 / 2
        || !std::ranges::any_of(query.projection, [&](auto term) { return projected_mean(query, term) != nullptr; }))
        return false;
    out.append(query.distinct ? "SELECT DISTINCT " : "SELECT ");
    for (std::size_t i = 0; i < query.projection.size(); ++i) {
        if (i) out.append(", ");
        if (auto mean = projected_mean(query, query.projection[i])) {
            auto index = std::to_string(i);
            append_decimal_mean(out, mean->reduction, "r.n" + index, "r.d" + index);
        } else {
            out.append("r.v").number(i);
        }
    }
    out.append(" FROM (");
    return true;
}

inline void append_decimal(builder& out, const ast::scalar_node& node, bool pg, segment part)
{
    using enum ast::value_operation;
    auto first = &node - node.links.first;
    int a = ast::decimal_scale(first->domain);
    int b = first->links.next ? ast::decimal_scale(first[first->links.next].domain) : 0;
    int target = ast::decimal_scale(node.domain);
    bool begin = part == segment::before, end = part == segment::after;
    auto op = node.operation;
    if (op == decimal_rescale && target == a) return;
    if (!pg) {
        if (begin) {
            out.append("refql_decimal(").number(unsigned(op) - unsigned(decimal_add)).append(",")
               .number(a).append(",").number(b).append(",").number(target).append(",").number(unsigned(node.mode)).append(",");
        } else out.append(end ? ")" : ",");
        return;
    }
    if (op == decimal_add || op == decimal_subtract) {
        if (begin) out.append("((");
        else {
            out.append(a == b ? ")" : ")::numeric");
            decimal_factor(out, target - (end ? b : a));
            if (end) out.append(a == b ? ")" : ")::bigint");
            else out.append(op == decimal_add ? " + (" : " - (");
        }
        return;
    }

    bool division = op == decimal_divide;
    int shift = target - a + (division ? b : -b);
    // A natural product already has the desired scale. For a finite
    // decimal shift, multiplying by an exact power of ten avoids SQL
    // division and lets PostgreSQL implement its native rounding rule.
    if (!division && shift == 0) {
        out.append(begin ? "(" : end ? ")" : " * ");
        return;
    }
    if (!division && shift < 0 && node.mode == rounding::half_away_from_zero) {
        if (begin) out.append("ROUND((");
        else if (!end) out.append(")::numeric * (");
        else out.append(")::numeric * 1e-").number(-shift).append(")::bigint");
        return;
    }
    if (begin) {
        if (division || shift < 0) {
            out.append("(SELECT ");
            append_ratio(out, "v.n", "v.d", node.mode);
            out.append(" FROM (SELECT ");
        }
        out.append("((");
    } else if (!end) {
        if (division) {
            out.append(")::numeric");
            decimal_factor(out, shift);
            out.append(") AS n, ((");
        } else out.append(")::numeric * (");
    } else {
        out.append(")::numeric");
        if (!division) decimal_factor(out, shift);
        if (!division && shift >= 0) out.append(")::bigint");
        else {
            if (division) decimal_factor(out, -shift);
            else {
                out.append(") AS n, (1::numeric");
                decimal_factor(out, -shift);
            }
            out.append(") AS d OFFSET 0) AS v)");
        }
    }
}

} // namespace refql::sql

#endif // REFQL_SQL_DECIMAL_H
