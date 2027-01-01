#ifndef REFQL_SQL_AST_TEMPORAL_H
#define REFQL_SQL_AST_TEMPORAL_H

#include <refql/sql/ast/statement.hpp>
#include <refql/temporal.hpp>
#include <tuple>

namespace refql::sql::ast {

// The order of the span domains is coarse to fine. Storage and bound
// values count ticks of their own domain, without an implicit rescale.
using temporal_types = std::tuple<std::chrono::sys_seconds, std::chrono::sys_days, refql::time_of_day,
    std::chrono::sys_time<std::chrono::milliseconds>, std::chrono::sys_time<std::chrono::microseconds>,
    std::chrono::days, std::chrono::hours, std::chrono::minutes, std::chrono::seconds,
    std::chrono::milliseconds, std::chrono::microseconds>;

// timestamp predates the other temporal domains. Preserve its original ID.
template<aggregate_input D>
using temporal_type = std::tuple_element_t<D == aggregate_input::timestamp ? 0 :
    1 + unsigned(D) - unsigned(aggregate_input::date), temporal_types>;

template<refql::detail::temporal T>
consteval aggregate_input temporal_domain()
{
    constexpr auto index = []<std::size_t... I>(std::index_sequence<I...>) {
        return (0 + ... + (std::same_as<T, std::tuple_element_t<I, temporal_types>> ? I : 0));
    }(std::make_index_sequence<std::tuple_size_v<temporal_types>>{});
    return index == 0 ? aggregate_input::timestamp : aggregate_input(unsigned(aggregate_input::date) + index - 1);
}

constexpr bool duration_domain(aggregate_input d)
{
    return d >= aggregate_input::span_days && d <= aggregate_input::span_us;
}

constexpr bool instant_domain(aggregate_input d)
{
    using enum aggregate_input;
    return d == timestamp || d == timestamp_ms || d == timestamp_us;
}

constexpr bool temporal_domain(aggregate_input d)
{
    return instant_domain(d) || d == aggregate_input::date || d == aggregate_input::clock_time || duration_domain(d);
}

constexpr std::int64_t tick_us(aggregate_input d)
{
    using enum aggregate_input;
    switch (d) {
    case date: case span_days: return 86'400'000'000;
    case span_hours: return 3'600'000'000;
    case span_minutes: return 60'000'000;
    case timestamp: case span_seconds: return 1'000'000;
    case timestamp_ms: case span_ms: return 1'000;
    default: return 1;
    }
}

constexpr aggregate_input span_of(aggregate_input d)
{
    using enum aggregate_input;
    return d == timestamp ? span_seconds : d == timestamp_ms ? span_ms : d == timestamp_us ? span_us : d;
}

// One result table for concepts, runtime-selected fields and backend
// validation. No field or parameter value is needed to determine a shape.
constexpr aggregate_input temporal_result(value_operation op, aggregate_input a, aggregate_input b)
{
    using enum aggregate_input;
    using enum value_operation;
    if (op == temporal_add && duration_domain(a) && instant_domain(b))
        return temporal_result(op, b, a);
    if (op == temporal_add || op == temporal_subtract) {
        if (duration_domain(a) && duration_domain(b)) return a > b ? a : b;
        if (instant_domain(a) && duration_domain(b)) {
            if (tick_us(a) <= tick_us(b)) return a;
            return b == span_ms ? timestamp_ms : timestamp_us;
        }
        if (op == temporal_subtract && instant_domain(a) && instant_domain(b))
            return tick_us(a) < tick_us(b) ? span_of(a) : span_of(b);
        if (a == date && b == span_days) return date;
        if (a == date && b == date && op == temporal_subtract) return span_days;
        if (a == span_days && b == date && op == temporal_add) return date;
    }
    if (op >= add_days && op <= add_years && b == i32 && (instant_domain(a) || a == date)) return a;
    return none;
}

constexpr bool temporal_operation(value_operation op)
{
    return op >= value_operation::statement_time && op <= value_operation::add_years;
}

constexpr bool valid_temporal(value_operation op, aggregate_input result, aggregate_input a, aggregate_input b)
{
    using enum value_operation;
    using enum aggregate_input;
    if (op == statement_time) return result == timestamp;
    if (op >= temporal_add) return result != none && temporal_result(op, a, b) == result;
    if (op == span_cast) return duration_domain(a) && duration_domain(result);
    if (op == ticks) return duration_domain(a) && result == i64;
    if (op == time_cast) return instant_domain(a) && instant_domain(result);
    if (op >= extract_hour && op <= extract_microsecond)
        return (a == clock_time || instant_domain(a)) && result == i32;
    if (!instant_domain(a) && a != date) return false;
    if (op >= extract_year && op <= extract_ordinal) return result == i32;
    if (op >= start_week && op <= start_year) return result == date;
    if (a == date) return false;
    if (op == time_part) return result == clock_time;
    if (op == date_part || op == floor_day) return result == date;
    if (op >= floor_hour && op <= floor_second) return result == timestamp;
    if (op == floor_ms) return result == timestamp_ms;
    return op == floor_us && result == timestamp_us;
}

} // namespace refql::sql::ast

#endif // REFQL_SQL_AST_TEMPORAL_H
