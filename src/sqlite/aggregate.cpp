#include "aggregate.hpp"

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

bool valid_projection(projection_term term)
{
    using enum aggregate_kind;
    switch (term.aggregate) {
    case count_rows:
        return term.input == aggregate_input::none && term.column == column_ref{};
    case none:
    case count:
        return term.input == aggregate_input::none;
    case minimum:
    case maximum:
        return term.input >= aggregate_input::i8 && term.input <= aggregate_input::timestamp;
    case sum:
    case average:
        return term.input >= aggregate_input::i8 && term.input <= aggregate_input::real64;
    }
    return false;
}

std::string aggregate_sql(projection_term term, const std::string& column)
{
    using enum aggregate_kind;
    std::string function;
    switch (term.aggregate) {
    case count_rows: return "COUNT(*)";
    case count:      return "COUNT(" + column + ")";
    case minimum:    function = "MIN"; break;
    case maximum:    function = "MAX"; break;
    case sum:        function = "SUM"; break;
    case average:    function = "AVG"; break;
    default: std::unreachable(); // Checked by valid_projection.
    }
    // FILTER keeps the original column (and its collation) as the operand.
    // The domain is a library enum, never a user value or parameter slot.
    return function + "(" + column + ") FILTER (WHERE refql_aggregate_input("
        + column + ", " + std::to_string(std::to_underlying(term.input)) + "))";
}

} // namespace refql::sqlite::detail
