#ifndef REFQL_TEMPORAL_H
#define REFQL_TEMPORAL_H

#include <chrono>
#include <compare>
#include <concepts>

namespace refql {

// Civil time without a date or time zone. The SQL end-of-day value
// 24:00:00 is distinct from 00:00:00.
struct time_of_day
{
    std::chrono::microseconds since_midnight{};
    auto operator<=>(const time_of_day&) const = default;
};

namespace detail {

template<class T>
concept fixed_duration = std::same_as<T, std::chrono::days> || std::same_as<T, std::chrono::hours>
    || std::same_as<T, std::chrono::minutes> || std::same_as<T, std::chrono::seconds>
    || std::same_as<T, std::chrono::milliseconds> || std::same_as<T, std::chrono::microseconds>;

template<class T>
concept instant = std::same_as<T, std::chrono::sys_seconds>
    || std::same_as<T, std::chrono::sys_time<std::chrono::milliseconds>>
    || std::same_as<T, std::chrono::sys_time<std::chrono::microseconds>>;

template<class T>
concept civil_date = std::same_as<T, std::chrono::sys_days> || instant<T>;

template<class T>
concept temporal = civil_date<T> || fixed_duration<T> || std::same_as<T, time_of_day>;

} // namespace detail
} // namespace refql

#endif // REFQL_TEMPORAL_H
