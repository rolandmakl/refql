#ifndef REFQL_SQL_TEMPORAL_H
#define REFQL_SQL_TEMPORAL_H

#include <refql/sql/ast/temporal.hpp>
#include "builder.hpp"

namespace refql::sql {

// Each part is emitted once by the normal flat-tree traversal. Even when
// converting units the SQL contains each operand and placeholder only once.
enum class segment { before, between, after };

inline void append_temporal(builder& out, const ast::scalar_node& node, bool pg, segment part)
{
    using enum ast::value_operation;
    using enum ast::aggregate_input;
    const auto op = node.operation;
    const auto target = node.domain;
    const bool begin = part == segment::before;
    const bool end = part == segment::after;
    if (op == statement_time) {
        if (begin) out.append(pg ? "date_trunc('second', statement_timestamp(), 'UTC')" : "unixepoch()");
        return;
    }
    const auto* first = &node - node.links.first;
    const auto a = first->domain;
    const auto b = first->links.next ? first[first->links.next].domain : none;
    // Durations are already stored as ticks. A same-unit conversion
    // needs neither a SQL cast nor a SQLite callback.
    if (op == ticks || ((op == span_cast || op == time_cast) && a == target)) return;
    if (!pg) {
        if (begin) {
            out.append("refql_temporal(").number(unsigned(op)).append(",").number(unsigned(a))
                .append(",").number(unsigned(b)).append(",").number(unsigned(target)).append(",");
        } else out.append(end ? ")" : ",");
        return;
    }
    auto scale = [&](auto from) {
        auto unit = ast::tick_us(from), tick = ast::tick_us(target);
        if (unit > tick) out.append(" * ").number(unit / tick);
        if (unit < tick) out.append(" / ").number(tick / unit);
    };
    if (op == span_cast || (ast::duration_domain(a) && ast::duration_domain(b))) {
        if (begin) out.append("((");
        else {
            out.append(")");
            scale(end && b != none ? b : a);
            out.append(end ? ")" : op == temporal_add ? " + (" : " - (");
        }
        return;
    }
    if (op == temporal_subtract && ast::instant_domain(a) && ast::instant_domain(b)) {
        if (begin) out.append("(EXTRACT(EPOCH FROM (");
        else if (end) {
            out.append("))");
            if (target != span_seconds) out.append(" * ").number(1000000 / ast::tick_us(target));
            out.append(")::bigint");
        } else out.append(" - ");
        return;
    }
    if (op == temporal_add || op == temporal_subtract || op >= add_days) {
        if (a == date || b == date) {
            if (a == date && b == date) {
                out.append(begin ? "(" : end ? ")::bigint" : " - ");
                return;
            }
            if (op != add_years && op != add_months) {
                if (begin) out.append("((");
                else {
                    out.append((end ? b : a) == date ? ")" : ")::integer");
                    out.append(end ? ")" : op == temporal_subtract ? " - (" : " + (");
                }
                return;
            }
        }
        // Do the calendar operation on UTC wall time so the session zone
        // cannot turn a 24-hour duration into a 23- or 25-hour day.
        auto close = [&](auto d) {
            if (ast::instant_domain(d)) out.append(" AT TIME ZONE 'UTC')");
            else if (d == date) out.append(")");
            else {
                out.append("::text || ' ");
                if (op == add_months) out.append("months");
                else if (op == add_years) out.append("years");
                else if (op == add_days || d == span_days) out.append("days");
                else if (d == span_hours) out.append("hours");
                else if (d == span_minutes) out.append("minutes");
                else if (d == span_seconds) out.append("seconds");
                else if (d == span_ms) out.append("milliseconds");
                else out.append("microseconds");
                out.append("')::interval");
            }
        };
        if (begin) out.append("(((");
        else if (!end) {
            close(a);
            out.append(op == temporal_subtract ? " - (" : " + (");
        } else {
            close(b);
            out.append(target == date ? "))::date" : ") AT TIME ZONE 'UTC')");
        }
        return;
    }
    if (op == time_cast) {
        if (ast::tick_us(a) <= ast::tick_us(target) && a != target) {
            if (begin) out.append("((TIMESTAMP 'epoch' + (trunc(EXTRACT(EPOCH FROM ");
            else out.append(target == timestamp ? "))::text || ' seconds')::interval) AT TIME ZONE 'UTC')"
                                               : ") * 1000)::text || ' milliseconds')::interval) AT TIME ZONE 'UTC')");
        }
        return;
    }
    if (op >= extract_year && op <= extract_microsecond) {
        constexpr std::string_view names[]{"year","month","day","isodow","doy","hour","minute","second","microseconds"};
        if (begin) {
            out.append("(trunc(EXTRACT(").append(names[unsigned(op)-unsigned(extract_year)]).append(" FROM (");
        } else {
            if (ast::instant_domain(a)) out.append(" AT TIME ZONE 'UTC'");
            out.append(op == extract_microsecond ? ")))::integer % 1000000)" : ")))::integer)");
        }
        return;
    }
    if (op == date_part || op == time_part || op == floor_day) {
        out.append(begin ? "(" : op == time_part ? " AT TIME ZONE 'UTC')::time" : " AT TIME ZONE 'UTC')::date");
        return;
    }
    if (begin) {
        constexpr std::string_view units[]{"week","month","quarter","year","day","hour","minute","second","milliseconds","microseconds"};
        out.append("(date_trunc('").append(units[unsigned(op)-unsigned(start_week)]).append("', (");
    } else {
        out.append(a == date ? ")::timestamp)" : " AT TIME ZONE 'UTC'))");
        out.append(target == date ? ")::date" : " AT TIME ZONE 'UTC')");
    }
}

} // namespace refql::sql

#endif // REFQL_SQL_TEMPORAL_H
