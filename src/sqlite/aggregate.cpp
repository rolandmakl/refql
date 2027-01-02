#include "aggregate.hpp"
#include "../sql/select.hpp"

#include "state.hpp"
#include "temporal.hpp"
#include "decimal.hpp"

#include <charconv>
#include <cmath>
#include <cstdint>
#include <exception>
#include <limits>
#include <utility>

namespace refql::sqlite::detail {

namespace {

bool valid_real(double number, aggregate_input input) noexcept
{
    return std::isfinite(number) && (input == aggregate_input::real64
        || (std::abs(number) <= std::numeric_limits<float>::max()
            && static_cast<double>(static_cast<float>(number)) == number));
}

bool valid_integer(sqlite3_int64 number, aggregate_input input) noexcept
{
    using enum aggregate_input;
    switch (input) {
    case boolean: return number == 0 || number == 1;
    case i8:  return std::in_range<std::int8_t>(number);
    case u8:  return std::in_range<std::uint8_t>(number);
    case i16: return std::in_range<std::int16_t>(number);
    case u16: return std::in_range<std::uint16_t>(number);
    case i32: return std::in_range<std::int32_t>(number);
    case u32: return std::in_range<std::uint32_t>(number);
    case u64: return number >= 0;
    case clock_time: return number >= 0 && number <= 86400000000LL;
    case i64: case date: case timestamp: case timestamp_ms: case timestamp_us:
    case span_days: case span_hours: case span_minutes: case span_seconds: case span_ms: case span_us: return true;
    default: return false;
    }
}

// SQLite would otherwise accept text in AVG and silently convert it to
// a number. Check every non-NULL input, including non-winning extrema.
bool matches(sqlite3_value* value, aggregate_input input) noexcept
{
    using enum aggregate_input;
    const auto type = sqlite3_value_type(value);
    if (type == SQLITE_NULL) return true;
    if (sql::ast::decimal_domain(input)) return type == SQLITE_INTEGER;
    if (input == text) return type == SQLITE_TEXT;
    if (input == real32 || input == real64)
        return type == SQLITE_FLOAT && valid_real(sqlite3_value_double(value), input);
    return type == SQLITE_INTEGER && valid_integer(sqlite3_value_int64(value), input);
}

void mismatch(sqlite3_context* context) noexcept
{
    sqlite3_result_error(context, "arithmetic value outside mapped domain", -1);
    sqlite3_result_error_code(context, SQLITE_MISMATCH);
}

// Generated SQL uses unary functions. Read each number once, before
// SQLite can coerce it, and return it without copying a sqlite3_value.
template<aggregate_input Domain, bool Divisor = false>
void checked_scalar(sqlite3_context* context, int, sqlite3_value** args) noexcept
{
    using enum aggregate_input;
    auto* value = args[0];
    const auto type = sqlite3_value_type(value);
    if (type == SQLITE_NULL) return sqlite3_result_null(context);
    if constexpr (Domain == text) {
        if (type != SQLITE_TEXT) return mismatch(context);
        sqlite3_result_value(context, value);
    } else if constexpr (Domain == real32 || Domain == real64) {
        if (type != SQLITE_FLOAT) return mismatch(context);
        const auto n = sqlite3_value_double(value);
        if (!valid_real(n, Domain)) return mismatch(context);
        if (Divisor && n == 0) return sqlite3_result_error(context, "division by zero", -1);
        sqlite3_result_double(context, n);
    } else {
        if (type != SQLITE_INTEGER) return mismatch(context);
        const auto n = sqlite3_value_int64(value);
        if (!valid_integer(n, Domain)) return mismatch(context);
        if (Divisor && n == 0) return sqlite3_result_error(context, "division by zero", -1);
        if constexpr (Domain == i64 || Domain == u64 || Domain == u32 || Domain == clock_time)
            sqlite3_result_int64(context, n);
        else
            sqlite3_result_int(context, static_cast<int>(n));
    }
}

// The input to an integer decoder is a complete JSON token emitted by
// SQLite. Preserve the previous wrong-kind error separately from range
// failures. Only the numeric token is parsed here, never a document.
template<aggregate_input Domain>
void json_scalar(sqlite3_context* context, int, sqlite3_value** args) noexcept
{
    auto* value = args[0];
    const auto type = sqlite3_value_type(value);
    if (type == SQLITE_NULL) return sqlite3_result_null(context);
    if (type != SQLITE_TEXT) return sqlite3_result_error(context, "malformed JSON", -1);
    if constexpr (Domain == aggregate_input::text) {
        sqlite3_result_value(context, value);
    } else {
        const auto* start = reinterpret_cast<const char*>(sqlite3_value_text(value));
        if (!start) return sqlite3_result_error_nomem(context);
        const auto size = sqlite3_value_bytes(value);
        if (std::string_view(start, size) == "null") return sqlite3_result_null(context);
        sqlite3_int64 n{};
        auto [end, ec] = std::from_chars(start, start + size, n);
        if (end != start + size || ec == std::errc::invalid_argument)
            return sqlite3_result_error(context, "malformed JSON", -1);
        if (ec != std::errc{} || !valid_integer(n, Domain)) return mismatch(context);
        sqlite3_result_int64(context, n);
    }
}

// Keep the original three-argument function available to existing SQL.
void checked_value(sqlite3_context* context, int, sqlite3_value** args) noexcept
{
    const auto domain = static_cast<aggregate_input>(sqlite3_value_int(args[1]));
    if (!matches(args[0], domain)) {
        mismatch(context);
    } else if (sqlite3_value_int(args[2]) && sqlite3_value_type(args[0]) != SQLITE_NULL
               && sqlite3_value_double(args[0]) == 0) {
        sqlite3_result_error(context, "division by zero", -1);
    } else {
        sqlite3_result_value(context, args[0]);
    }
}

// SQLite CAST saturates overflowing integers. Check before conversion,
// then let the outer check enforce the target C++ domain.
void convert_value(sqlite3_context* context, int, sqlite3_value** args) noexcept
{
    const auto target = static_cast<aggregate_input>(sqlite3_value_int(args[1]));
    if (sqlite3_value_type(args[0]) == SQLITE_NULL)
        return sqlite3_result_null(context);
    const auto value = sqlite3_value_double(args[0]);
    if (target == aggregate_input::real64)
        return sqlite3_result_double(context, value);
    if (target == aggregate_input::real32) {
        if (std::abs(value) > std::numeric_limits<float>::max())
            return sqlite3_result_error(context, "cast outside float range", -1);
        return sqlite3_result_double(context, static_cast<float>(value));
    }
    if (sqlite3_value_type(args[0]) == SQLITE_INTEGER)
        return sqlite3_result_value(context, args[0]);
    if (!(value >= -0x1p63 && value < 0x1p63))
        return sqlite3_result_error(context, "cast outside integer range", -1);
    sqlite3_result_int64(context, static_cast<sqlite3_int64>(value));
}

template<bool Up>
void whole_value(sqlite3_context* context, int, sqlite3_value** args) noexcept
{
    if (sqlite3_value_type(args[0]) == SQLITE_NULL)
        return sqlite3_result_null(context);
    auto value = sqlite3_value_double(args[0]);
    sqlite3_result_double(context, Up ? std::ceil(value) : std::floor(value));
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

sql::sqlite_json_support json_support() noexcept
{
    using enum sql::sqlite_json_support;
    const auto version = sqlite3_libversion_number();
    return version >= 3045000 ? binary : version >= 3038000 ? arrow : legacy;
}

result<void> register_aggregate_check(sqlite3* db)
{
    const int flags = SQLITE_UTF8 | SQLITE_DIRECTONLY | SQLITE_DETERMINISTIC;
    int rc = sqlite3_create_function_v2(db, "refql_aggregate_input", 2, flags,
                                        nullptr, check_input, nullptr, nullptr, nullptr);
    if (rc != SQLITE_OK)
        return check(db, rc, "register aggregate input check");
    rc = sqlite3_create_function_v2(db, "refql_decimal", -1, flags, nullptr, decimal_value, nullptr, nullptr, nullptr);
    if (rc == SQLITE_OK)
        rc = sqlite3_create_window_function(db, "refql_decimal_sum", 1, flags, nullptr,
            decimal_step<false>, decimal_final, decimal_final, decimal_step<true>, nullptr);
    if (rc == SQLITE_OK)
        rc = sqlite3_create_window_function(db, "refql_decimal_avg", 3, flags, nullptr,
            decimal_step<false>, decimal_final, decimal_final, decimal_step<true>, nullptr);
    if (rc == SQLITE_OK)
        rc = sqlite3_create_function_v2(db, "refql_checked", 3, flags, nullptr, checked_value, nullptr, nullptr, nullptr);
    auto add = [&]<aggregate_input Domain, bool Divisor = false>() {
        if (rc == SQLITE_OK)
            rc = sqlite3_create_function_v2(db, sql::sqlite_check_name(Domain, Divisor), 1, flags, nullptr,
                                            checked_scalar<Domain, Divisor>, nullptr, nullptr, nullptr);
    };
    using enum aggregate_input;
    auto numbers = [&]<aggregate_input... Domains>() {
        (add.operator()<Domains>(), ...);
        (add.operator()<Domains, true>(), ...);
    };
    numbers.operator()<i8, u8, i16, u16, i32, u32, i64, u64, real32, real64>();
    add.operator()<boolean>();
    add.operator()<text>();
    add.operator()<clock_time>();
    const auto support = json_support();
    auto add_json = [&]<aggregate_input Domain>() {
        const auto* name = sql::sqlite_json_check(Domain, support);
        if (rc == SQLITE_OK && name)
            rc = sqlite3_create_function_v2(db, name, 1, flags, nullptr,
                                            json_scalar<Domain>, nullptr, nullptr, nullptr);
    };
    [&]<aggregate_input... Domains>() {
        (add_json.operator()<Domains>(), ...);
    }.operator()<i8, u8, i16, u16, i32, u32, i64, u64, text>();
    if (rc == SQLITE_OK)
        rc = sqlite3_create_function_v2(db, "refql_temporal", -1, flags, nullptr, temporal_value, nullptr, nullptr, nullptr);
    if (rc == SQLITE_OK)
        rc = sqlite3_create_function_v2(db, "refql_convert", 2, flags, nullptr, convert_value, nullptr, nullptr, nullptr);
    if (rc == SQLITE_OK)
        rc = sqlite3_create_function_v2(db, "refql_floor", 1, flags, nullptr, whole_value<false>, nullptr, nullptr, nullptr);
    if (rc == SQLITE_OK)
        rc = sqlite3_create_function_v2(db, "refql_ceil", 1, flags, nullptr, whole_value<true>, nullptr, nullptr, nullptr);
    return check(db, rc, "register arithmetic check");
}

std::string_view append_aggregate(sql::builder& out, std::span<const sql::ast::source> sources, projection_term term,
                                  std::string_view input, std::string_view filter)
{
    using enum aggregate_kind;
    if (sql::ast::decimal_domain(term.input) && (term.aggregate == sum || term.aggregate == average)) {
        out.append(term.aggregate == sum ? "refql_decimal_sum(" : "refql_decimal_avg(");
        if (input.empty()) sql::append_column(out, sources, term.column);
        else out.append(input);
        if (term.aggregate == average) {
            auto shift = int(sql::ast::decimal_scale(term.domain)) - int(sql::ast::decimal_scale(term.input));
            out.append(",").append(std::to_string(shift)).append(",").number(unsigned(term.mode));
        }
        out.append(")");
        if (!filter.empty()) out.append(" FILTER (WHERE ").append(filter).append(")");
        return {};
    }
    switch (term.aggregate) {
    case count_rows: out.append("COUNT(*"); break;
    case count_distinct: out.append("COUNT(DISTINCT "); break;
    case count:   out.append("COUNT("); break;
    case minimum: out.append("MIN("); break;
    case maximum: out.append("MAX("); break;
    case sum:     out.append("SUM("); break;
    case average: out.append("AVG("); break;
    default: std::terminate();
    }
    if (!input.empty()) out.append(input);
    else if (term.aggregate != count_rows) sql::append_column(out, sources, term.column);
    out.append(")");
    if (!input.empty() || term.aggregate == count_rows || term.aggregate == count || term.aggregate == count_distinct) {
        if (!filter.empty()) out.append(" FILTER (WHERE ").append(filter).append(")");
        return {};
    }
    // FILTER preserves the original operand and its collation.
    out.append(" FILTER (WHERE ");
    if (!filter.empty()) out.append("CASE WHEN ").append(filter).append(" THEN ");
    out.append("refql_aggregate_input(");
    sql::append_column(out, sources, term.column);
    out.append(", ").number(static_cast<std::size_t>(term.input)).append(")");
    if (!filter.empty()) out.append(" ELSE FALSE END");
    out.append(")");
    return {};
}

} // namespace refql::sqlite::detail
