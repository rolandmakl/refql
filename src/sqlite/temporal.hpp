#ifndef REFQL_SQLITE_TEMPORAL_H
#define REFQL_SQLITE_TEMPORAL_H

#include <refql/sql/ast/temporal.hpp>
#include <sqlite3.h>
#include <limits>
#include <optional>

namespace refql::sqlite::detail {

namespace temporal {

using count = std::int64_t;
using domain = sql::ast::aggregate_input;
using operation = sql::ast::value_operation;
using sql::ast::tick_us;
constexpr count minimum = std::numeric_limits<count>::min();
constexpr count maximum = std::numeric_limits<count>::max();

inline std::optional<count> add(count a, count b, bool subtract = false)
{
    if (subtract) {
        if ((b < 0 && a > maximum + b) || (b > 0 && a < minimum + b)) return {};
        return a - b;
    }
    if ((b > 0 && a > maximum - b) || (b < 0 && a < minimum - b)) return {};
    return a + b;
}

inline std::optional<count> scale(count value, count from, count to, bool floor = false)
{
    if (from <= to) {
        auto divisor = to / from;
        return value / divisor - (floor && value % divisor < 0);
    }
    auto multiplier = from / to;
    if (value > maximum / multiplier || value < minimum / multiplier) return {};
    return value * multiplier;
}

inline std::optional<count> evaluate(operation op, domain a, domain b, domain target, count x, count y)
{
    using namespace std::chrono;
    using enum operation;
    auto unit = tick_us(a);
    auto dest = tick_us(target);
    if (op == ticks) return x;
    if (op == time_cast || op == span_cast) return scale(x, unit, dest);
    if (op == temporal_add || op == temporal_subtract) {
        auto left = scale(x, unit, dest);
        auto right = scale(y, tick_us(b), dest);
        if (!left || !right) return {};
        return temporal::add(*left, *right, op == temporal_subtract);
    }
    if (op >= floor_hour && op <= floor_us) {
        auto quantum = op == floor_hour ? tick_us(domain::span_hours)
                     : op == floor_minute ? tick_us(domain::span_minutes) : dest;
        auto whole = scale(x, unit, quantum, true);
        return whole ? scale(*whole, quantum, dest) : std::nullopt;
    }
    constexpr auto day_us = tick_us(domain::date);
    auto per_day = day_us / unit;
    // Euclidean split, including negative instants and INT64_MIN.
    count d = x / per_day;
    count rest = x % per_day;
    if (rest < 0) { rest += per_day; --d; }
    count time = a == domain::clock_time ? x : rest * unit;
    switch (op) {
    case time_part: return time;
    case extract_hour: return time / 3600000000;
    case extract_minute: return time / 60000000 % 60;
    case extract_second: return time / 1000000 % 60;
    case extract_microsecond: return time % 1000000;
    default: break;
    }
    constexpr auto first = sys_days{year{1}/January/1}.time_since_epoch().count();
    constexpr auto last = sys_days{year{9999}/December/31}.time_since_epoch().count();
    if (d < first || d > last) return {};
    auto date = sys_days{days{d}};
    auto civil = year_month_day{date};
    auto m = unsigned(civil.month());
    switch (op) {
    case date_part: case floor_day: return d;
    case extract_year: return int(civil.year());
    case extract_month: return m;
    case extract_day: return unsigned(civil.day());
    case extract_weekday: return weekday{date}.iso_encoding();
    case extract_ordinal: return (date - sys_days{civil.year()/January/1}).count() + 1;
    case start_week: return d - (weekday{date}.iso_encoding() - 1);
    case start_month: return d - (unsigned(civil.day()) - 1);
    case start_quarter: return sys_days{civil.year()/month{1 + 3*((m-1)/3)}/1}.time_since_epoch().count();
    case start_year: return sys_days{civil.year()/January/1}.time_since_epoch().count();
    case add_days: d += y; break;
    case add_months: case add_years: {
        auto serial = int(civil.year()) * 12 + count(m) - 1 + y * (op == add_years ? 12 : 1);
        if (serial < 12 || serial >= 120000) return {};
        auto ym = year{int(serial / 12)}/month{unsigned(serial % 12 + 1)};
        auto candidate = ym / civil.day();
        d = (candidate.ok() ? sys_days{candidate} : sys_days{ym/std::chrono::last}).time_since_epoch().count();
        break;
    }
    default: return {};
    }
    if (d < first || d > last) return {};
    return d * per_day + rest;
}

} // namespace temporal

inline void temporal_value(sqlite3_context* context, int argc, sqlite3_value** args) noexcept
{
    auto fail = [&] { sqlite3_result_error(context, "invalid temporal operation or out-of-range value", -1); };
    if (argc != 5 && argc != 6) return fail();
    for (int i = 0; i < argc; ++i) {
        auto type = sqlite3_value_type(args[i]);
        if (i >= 4 && type == SQLITE_NULL) return sqlite3_result_null(context);
        if (type != SQLITE_INTEGER) return fail();
    }
    auto op = temporal::operation(sqlite3_value_int(args[0]));
    auto a = temporal::domain(sqlite3_value_int(args[1]));
    auto b = temporal::domain(sqlite3_value_int(args[2]));
    auto target = temporal::domain(sqlite3_value_int(args[3]));
    if (!sql::ast::temporal_operation(op) || op == temporal::operation::statement_time
        || (op >= temporal::operation::temporal_add) != (argc == 6)
        || !sql::ast::valid_temporal(op, target, a, b)) return fail();
    auto x = sqlite3_value_int64(args[4]);
    auto y = argc == 6 ? sqlite3_value_int64(args[5]) : 0;
    if (b == temporal::domain::i32 && !std::in_range<int>(y)) return fail();
    auto result = temporal::evaluate(op, a, b, target, x, y);
    if (!result) return fail();
    sqlite3_result_int64(context, *result);
}

} // namespace refql::sqlite::detail

#endif // REFQL_SQLITE_TEMPORAL_H
