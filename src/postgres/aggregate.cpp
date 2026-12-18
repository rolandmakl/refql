#include "aggregate.hpp"
#include "identifier.hpp"

namespace refql::postgres::detail {
namespace {

data_type storage(aggregate_input input)
{
    using enum aggregate_input;
    switch (input) {
    case i8: case u8: case i16: return data_type::smallint;
    case u16: case i32:         return data_type::integer;
    case u32: case i64: case u64: return data_type::bigint;
    case real32: return data_type::real;
    case real64: return data_type::double_precision;
    case text: return data_type::text;
    case timestamp: return data_type::timestamptz;
    default: std::unreachable();
    }
}

std::string domain(aggregate_input input, const std::string& field)
{
    using enum aggregate_input;
    switch (input) {
    case i8:  return field + " BETWEEN -128 AND 127";
    case u8:  return field + " BETWEEN 0 AND 255";
    case u16: return field + " BETWEEN 0 AND 65535";
    case u32: return field + " BETWEEN 0 AND 4294967295";
    case u64: return field + " >= 0";
    case real32:
    case real64:
        return field + " > '-Infinity' AND " + field + " < 'Infinity'";
    case timestamp:
        return "isfinite(" + field + ") AND date_trunc('second', " + field + ") = " + field;
    default: return {};
    }
}

std::string check_input(aggregate_input input, const std::string& field)
{
    auto type = "pg_typeof(" + field + ")";
    auto valid = type + " = '" + std::string(type_name(storage(input))) + "'::regtype";
    if (auto bounds = domain(input, field); !bounds.empty())
        valid += " AND (" + field + " IS NULL OR (" + bounds + "))";

    // A bad value must fail even when MIN/MAX would hide it. PostgreSQL
    // has no expression-level RAISE. A row-dependent invalid boolean cast
    // signals 22P02 without transmitting the offending value or installing
    // functions on the server. Valid and NULL inputs pass through unchanged.
    return " FILTER (WHERE CASE WHEN " + valid + " THEN TRUE ELSE "
        "('refql invalid aggregate input of type ' || " + type + "::text)::boolean END)";
}

} // namespace

std::string aggregate_sql(projection_term term, const std::string& column)
{
    using enum aggregate_kind;
    if (term.aggregate == count)
        return "COUNT(" + column + ")";
    auto check = check_input(term.input, column);
    switch (term.aggregate) {
    case minimum: return "MIN(" + column + ")" + check;
    case maximum: return "MAX(" + column + ")" + check;
    case average: return "(AVG(" + column + ")" + check + ")::double precision";
    case sum:
        if (term.input == aggregate_input::real32 || term.input == aggregate_input::real64)
            return "SUM(" + column + "::double precision)" + check;
        // PostgreSQL widens SUM(bigint) to numeric. The cast checks overflow.
        return "(SUM(" + column + ")" + check + ")::bigint";
    default: std::unreachable();
    }
}

} // namespace refql::postgres::detail
