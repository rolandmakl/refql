#ifndef REFQL_QUERY_TEMPORAL_H
#define REFQL_QUERY_TEMPORAL_H

#include <refql/query/scalar.hpp>

namespace refql::detail {

template<class T>
concept calendar_item = scalar_item<T> && civil_date<scalar_type_t<T>>;

template<class T>
concept instant_item = scalar_item<T> && instant<scalar_type_t<T>>;

template<class T>
concept clock_item = instant_item<T> || (scalar_item<T> && std::same_as<scalar_type_t<T>, time_of_day>);

template<class T>
concept span_item = scalar_item<T> && fixed_duration<scalar_type_t<T>>;

template<class L, class R, value_operation Op>
concept temporal_pair = (scalar_item<L> || scalar_item<R>) && temporal<scalar_type_t<L>> && temporal<scalar_type_t<R>>
    && (sql::ast::temporal_result(Op, scalar_domain<scalar_type_t<L>>(), scalar_domain<scalar_type_t<R>>())
        != aggregate_input::none);

template<value_operation Op, class L, class R>
constexpr auto temporal_binary(L lhs, R rhs)
{
    constexpr auto output = sql::ast::temporal_result(Op, scalar_domain<scalar_type_t<L>>(), scalar_domain<scalar_type_t<R>>());
    return function<Op, sql::ast::temporal_type<output>>(std::move(lhs), std::move(rhs));
}

// A field token carries its identity in the type. Keep a direct calendar
// projection structural so generated_column can reflect it even though
// the general scalar_function stores its operands in a std::tuple.
template<value_operation Op, typed_field Field>
struct calendar_field : scalar_tag
{
    using value_type = std::chrono::sys_days;
    template<class S> static consteval bool accepts() { return value_allowed<S, Field>(); }
    template<class S> static consteval bool nullable() { return nullable_value<S, Field>(); }
    static constexpr std::size_t node_count() { return 2; }
    void visit(auto&) const {}

    static constexpr auto expression() { return function<Op, value_type>(Field{}); }

    template<class S>
    constexpr void emit(value_storage& storage) const { expression().template emit<S>(storage); }
};

template<value_operation Op, class T>
constexpr auto calendar_projection(T value)
{
    if constexpr (typed_field<T>) return calendar_field<Op, T>{};
    else return function<Op, std::chrono::sys_days>(std::move(value));
}

template<class T>
concept calendar_count = std::same_as<T, int> || (scalar_item<T> && std::same_as<scalar_type_t<T>, int>);

} // namespace refql::detail

namespace refql {

template<class L, class R> requires detail::temporal_pair<L, R, value_operation::temporal_add>
[[nodiscard]] constexpr auto operator+(L lhs, R rhs)
{
    return detail::temporal_binary<value_operation::temporal_add>(std::move(lhs), std::move(rhs));
}

template<class L, class R> requires detail::temporal_pair<L, R, value_operation::temporal_subtract>
[[nodiscard]] constexpr auto operator-(L lhs, R rhs)
{
    return detail::temporal_binary<value_operation::temporal_subtract>(std::move(lhs), std::move(rhs));
}

[[nodiscard]] constexpr auto now()
{
    return detail::function<value_operation::statement_time, std::chrono::sys_seconds>();
}

template<detail::calendar_item T>
[[nodiscard]] constexpr auto year(T value)
{
    return detail::function<value_operation::extract_year, int>(std::move(value));
}

template<detail::calendar_item T>
[[nodiscard]] constexpr auto month(T value)
{
    return detail::function<value_operation::extract_month, int>(std::move(value));
}

template<detail::calendar_item T>
[[nodiscard]] constexpr auto day(T value)
{
    return detail::function<value_operation::extract_day, int>(std::move(value));
}

template<detail::calendar_item T>
[[nodiscard]] constexpr auto weekday(T value)
{
    return detail::function<value_operation::extract_weekday, int>(std::move(value));
}

template<detail::calendar_item T>
[[nodiscard]] constexpr auto day_of_year(T value)
{
    return detail::function<value_operation::extract_ordinal, int>(std::move(value));
}

template<detail::clock_item T>
[[nodiscard]] constexpr auto hour(T value)
{
    return detail::function<value_operation::extract_hour, int>(std::move(value));
}

template<detail::clock_item T>
[[nodiscard]] constexpr auto minute(T value)
{
    return detail::function<value_operation::extract_minute, int>(std::move(value));
}

template<detail::clock_item T>
[[nodiscard]] constexpr auto second(T value)
{
    return detail::function<value_operation::extract_second, int>(std::move(value));
}

template<detail::clock_item T>
[[nodiscard]] constexpr auto microsecond(T value)
{
    return detail::function<value_operation::extract_microsecond, int>(std::move(value));
}

template<detail::instant_item T>
[[nodiscard]] constexpr auto date_of(T value)
{
    return detail::calendar_projection<value_operation::date_part>(std::move(value));
}

template<detail::instant_item T>
[[nodiscard]] constexpr auto time_of(T value)
{
    return detail::function<value_operation::time_part, time_of_day>(std::move(value));
}

template<detail::calendar_item T>
[[nodiscard]] constexpr auto start_of_week(T value)
{
    return detail::function<value_operation::start_week, std::chrono::sys_days>(std::move(value));
}

template<detail::calendar_item T>
[[nodiscard]] constexpr auto start_of_month(T value)
{
    return detail::calendar_projection<value_operation::start_month>(std::move(value));
}

template<detail::calendar_item T>
[[nodiscard]] constexpr auto start_of_quarter(T value)
{
    return detail::function<value_operation::start_quarter, std::chrono::sys_days>(std::move(value));
}

template<detail::calendar_item T>
[[nodiscard]] constexpr auto start_of_year(T value)
{
    return detail::calendar_projection<value_operation::start_year>(std::move(value));
}

template<detail::calendar_item T, detail::calendar_count N>
[[nodiscard]] constexpr auto add_days(T value, N n)
{
    return detail::temporal_binary<value_operation::add_days>(std::move(value), std::move(n));
}

template<detail::calendar_item T, detail::calendar_count N>
[[nodiscard]] constexpr auto add_months(T value, N n)
{
    return detail::temporal_binary<value_operation::add_months>(std::move(value), std::move(n));
}

template<detail::calendar_item T, detail::calendar_count N>
[[nodiscard]] constexpr auto add_years(T value, N n)
{
    return detail::temporal_binary<value_operation::add_years>(std::move(value), std::move(n));
}

template<detail::fixed_duration Unit, detail::instant_item T>
[[nodiscard]] constexpr auto floor(T value)
{
    using namespace std::chrono;
    constexpr auto operation = [] {
        using enum value_operation;
        if constexpr (std::same_as<Unit, days>) return floor_day;
        if constexpr (std::same_as<Unit, hours>) return floor_hour;
        if constexpr (std::same_as<Unit, minutes>) return floor_minute;
        if constexpr (std::same_as<Unit, seconds>) return floor_second;
        if constexpr (std::same_as<Unit, milliseconds>) return floor_ms;
        return floor_us;
    }();
    using result_type = std::conditional_t<std::same_as<Unit, hours> || std::same_as<Unit, minutes>,
                                           sys_seconds, sys_time<Unit>>;
    return detail::function<operation, result_type>(std::move(value));
}

template<detail::fixed_duration Unit, detail::span_item T>
[[nodiscard]] constexpr auto duration_cast(T value)
{
    return detail::function<value_operation::span_cast, Unit>(std::move(value));
}

template<detail::fixed_duration Unit, detail::span_item T>
[[nodiscard]] constexpr auto duration_count(T value)
{
    return detail::function<value_operation::ticks, std::int64_t>(refql::duration_cast<Unit>(std::move(value)));
}

template<class Unit, detail::instant_item T> requires detail::instant<std::chrono::sys_time<Unit>>
[[nodiscard]] constexpr auto time_point_cast(T value)
{
    return detail::function<value_operation::time_cast, std::chrono::sys_time<Unit>>(std::move(value));
}

template<detail::span_item T>
[[nodiscard]] constexpr auto abs(T value)
{
    return detail::function<value_operation::absolute, typename T::value_type>(std::move(value));
}

namespace detail {
using refql::operator+;
using refql::operator-;
}

} // namespace refql

#endif // REFQL_QUERY_TEMPORAL_H
