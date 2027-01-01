#include "aggregate.hpp"
#include "../sql/select.hpp"
#include "identifier.hpp"

#include <exception>

namespace refql::postgres::detail {
namespace {

data_type storage(aggregate_input input)
{
    using enum aggregate_input;
    if (sql::ast::decimal_domain(input)) return data_type::bigint;
    switch (input) {
    case i8: case u8: case i16: return data_type::smallint;
    case u16: case i32:         return data_type::integer;
    case u32: case i64: case u64: return data_type::bigint;
    case real32: return data_type::real;
    case real64: return data_type::double_precision;
    case text: return data_type::text;
    case timestamp: case timestamp_ms: case timestamp_us: return data_type::timestamptz;
    case date: return data_type::date;
    case clock_time: return data_type::time;
    case span_days: case span_hours: case span_minutes: case span_seconds: case span_ms: case span_us:
        return data_type::bigint;
    default: std::terminate();
    }
}

void append_domain(sql::builder& out, aggregate_input input, auto field)
{
    using enum aggregate_input;
    std::string_view bounds;
    switch (input) {
    case i8:  bounds = " BETWEEN -128 AND 127"; break;
    case u8:  bounds = " BETWEEN 0 AND 255"; break;
    case u16: bounds = " BETWEEN 0 AND 65535"; break;
    case u32: bounds = " BETWEEN 0 AND 4294967295"; break;
    case u64: bounds = " >= 0"; break;
    case real32: case real64: case date: case timestamp_us: case timestamp_ms: case timestamp: break;
    default: return;
    }
    out.append(" AND (");
    field();
    out.append(" IS NULL OR (");
    if (sql::ast::instant_domain(input) || input == date) {
        out.append("isfinite(");
        field();
        out.append(")");
        if (input == timestamp || input == timestamp_ms) {
            out.append(input == timestamp ? " AND date_bin(interval '1 second', "
                                          : " AND date_bin(interval '1 millisecond', ");
            field();
            out.append(", timestamptz '2000-01-01 00:00:00+00') = ");
            field();
        }
    } else if (input == real32 || input == real64) {
        field();
        out.append(" > '-Infinity' AND ");
        field();
        out.append(" < 'Infinity'");
    } else {
        field();
        out.append(bounds);
    }
    out.append("))");
}

} // namespace

std::string_view append_aggregate(sql::builder& out, std::span<const sql::ast::source> sources, projection_term term,
                                  std::string_view input, std::string_view filter)
{
    using enum aggregate_kind;
    auto field = [&] { sql::append_column(out, sources, term.column); };
    bool real = term.input == aggregate_input::real32 || term.input == aggregate_input::real64;
    switch (term.aggregate) {
    case count_rows: out.append("COUNT(*"); break;
    case count_distinct: out.append("COUNT(DISTINCT "); break;
    case count:   out.append("COUNT("); break;
    case minimum: out.append("MIN("); break;
    case maximum: out.append("MAX("); break;
    case average: out.append("(AVG("); break;
    case sum:     out.append(real ? "SUM(" : "(SUM("); break;
    default: std::terminate();
    }
    if (!input.empty()) out.append(input);
    else if (term.aggregate != count_rows) field();
    if (term.aggregate == sum && real)
        out.append("::double precision");
    out.append(")");
    if (!input.empty() || term.aggregate == count_rows || term.aggregate == count || term.aggregate == count_distinct) {
        if (!filter.empty()) out.append(" FILTER (WHERE ").append(filter).append(")");
    } else {

        // A row-dependent invalid boolean cast signals 22P02 even when
        // MIN/MAX would otherwise hide an invalid input.
        out.append(" FILTER (WHERE ");
        if (!filter.empty()) out.append("CASE WHEN ").append(filter).append(" THEN ");
        out.append("CASE WHEN pg_typeof(");
        field();
        out.append(") = '").append(type_name(storage(term.input))).append("'::regtype");
        append_domain(out, term.input, field);
        out.append(" THEN TRUE ELSE ('refql invalid aggregate input of type ' || pg_typeof(");
        field();
        out.append(")::text)::boolean END");
        if (!filter.empty()) out.append(" ELSE FALSE END");
        out.append(")");
    }
    // Finish the cast after any OVER clause.
    if (term.aggregate == average)
        return ")::double precision";
    if (term.aggregate == sum && !real)
        return ")::bigint";
    return {};
}

} // namespace refql::postgres::detail
