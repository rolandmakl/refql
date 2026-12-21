#include "aggregate.hpp"
#include "../sql/select.hpp"

#include "state.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

namespace refql::sqlite::detail {

namespace {

// SQLite would otherwise accept text in AVG and silently convert it to
// a number. Check every non-NULL input, including non-winning extrema.
bool matches(sqlite3_value* value, aggregate_input input) noexcept
{
    using enum aggregate_input;
    const auto type = sqlite3_value_type(value);
    if (type == SQLITE_NULL)
        return true;
    if (input == text)
        return type == SQLITE_TEXT;
    if (input == real32 || input == real64) {
        if (type != SQLITE_FLOAT)
            return false;
        const double number = sqlite3_value_double(value);
        return std::isfinite(number) && (input == real64
            || (std::abs(number) <= std::numeric_limits<float>::max()
                && static_cast<double>(static_cast<float>(number)) == number));
    }
    if (type != SQLITE_INTEGER)
        return false;
    const auto number = sqlite3_value_int64(value);
    switch (input) {
    case i8:  return std::in_range<std::int8_t>(number);
    case u8:  return std::in_range<std::uint8_t>(number);
    case i16: return std::in_range<std::int16_t>(number);
    case u16: return std::in_range<std::uint16_t>(number);
    case i32: return std::in_range<std::int32_t>(number);
    case u32: return std::in_range<std::uint32_t>(number);
    case u64: return number >= 0;
    case i64:
    case timestamp: return true;
    default: return false;
    }
}

void check_input(sqlite3_context* context, int, sqlite3_value** args) noexcept
{
    const auto domain = static_cast<aggregate_input>(sqlite3_value_int(args[1]));
    if (!matches(args[0], domain)) {
        sqlite3_result_error(context, "aggregate input does not match the declared field type", -1);
        sqlite3_result_error_code(context, SQLITE_MISMATCH);
        return;
    }
    sqlite3_result_int(context, 1);
}

} // namespace

result<void> register_aggregate_check(sqlite3* db)
{
    const int flags = SQLITE_UTF8 | SQLITE_DIRECTONLY | SQLITE_DETERMINISTIC;
    int rc = sqlite3_create_function_v2(db, "refql_aggregate_input", 2, flags,
                                        nullptr, check_input, nullptr, nullptr, nullptr);
    return check(db, rc, "register aggregate input check");
}

void append_aggregate(sql::builder& out, std::span<const source_description> sources, projection_term term)
{
    using enum aggregate_kind;
    switch (term.aggregate) {
    case count:   out.append("COUNT("); break;
    case minimum: out.append("MIN("); break;
    case maximum: out.append("MAX("); break;
    case sum:     out.append("SUM("); break;
    case average: out.append("AVG("); break;
    default: std::unreachable();
    }
    sql::append_column(out, sources, term.column);
    out.append(")");
    if (term.aggregate == count)
        return;
    // FILTER preserves the original operand and its collation.
    out.append(" FILTER (WHERE refql_aggregate_input(");
    sql::append_column(out, sources, term.column);
    out.append(", ").number(std::to_underlying(term.input)).append("))");
}

} // namespace refql::sqlite::detail
