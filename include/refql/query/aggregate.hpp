#ifndef REFQL_AGGREGATE_H
#define REFQL_AGGREGATE_H

#include <refql/temporal.hpp>
#include <refql/sql/ast/temporal.hpp>
#include <concepts>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>

#include <refql/detail/integer.hpp>
#include <refql/query/field.hpp>

namespace refql {

namespace detail {

struct window_specification {};
struct programmed_aggregate_tag {};

template<class T>
concept typed_field = std::same_as<T, field_expression<T::member, typename T::role_type>>;

template<class T>
consteval aggregate_input input_domain()
{
    using enum aggregate_input;
    if constexpr (decimal_value<T>) return sql::ast::decimal_domain(T::scale);
    else if constexpr (std::same_as<T, float>)
        return real32;
    else if constexpr (std::same_as<T, double>)
        return real64;
    else if constexpr (std::same_as<T, std::string>)
        return text;
    else if constexpr (temporal<T>)
        return sql::ast::temporal_domain<T>();
    else if constexpr (integer_value<T>) {
        constexpr int bits = std::numeric_limits<T>::digits + std::signed_integral<T>;
        if constexpr (bits == 8)  return std::signed_integral<T> ? i8 : u8;
        if constexpr (bits == 16) return std::signed_integral<T> ? i16 : u16;
        if constexpr (bits == 32) return std::signed_integral<T> ? i32 : u32;
        if constexpr (bits == 64) return std::signed_integral<T> ? i64 : u64;
    }
    return none;
}

template<class Field>
concept ordered_field = typed_field<Field>
    && (input_domain<typename Field::value_type>() != aggregate_input::none);

template<class Field>
concept numeric_field = ordered_field<Field> && std::is_arithmetic_v<typename Field::value_type>;

template<class Item, expression_op Op, class V = no_operand>
struct aggregate_comparison : predicate_tag
{
    using owner_type = void;
    using role_type = void;
    [[no_unique_address]] V operand;

    template<class Scope>
    static consteval bool accepts()
    {
        return grouped_scope<Scope> && Item::template accepted<Scope>;
    }

    template<class Scope>
    static constexpr void describe(predicate_tree& nodes, std::size_t& slot)
    {
        constexpr auto expr = Item::template term<Scope>();
        constexpr bool binds = !std::same_as<V, no_operand>;
        nodes.push_back({Op, expr.column, binds ? ++slot : 0, binds, expr.aggregate, expr.input});
    }

    template<class Visitor>
    void visit(Visitor& visitor) const
    {
        if constexpr (!std::same_as<V, no_operand>)
            visitor(std::type_identity<aggregate_comparison>{}, operand);
    }
};

template<class Item, sort_direction Direction>
struct aggregate_ordering
{
    template<grouped_scope Scope> requires Item::template accepted<Scope>
    static consteval sort_term term()
    {
        constexpr auto expr = Item::template term<Scope>();
        return {expr.column, Direction, expr.aggregate, expr.input};
    }
};

template<aggregate_kind Kind, class Field = void>
struct aggregate_expression
{
    using field = Field;
    static constexpr auto kind = Kind;

    static consteval auto result_type()
    {
        if constexpr (Kind == aggregate_kind::count_rows || Kind == aggregate_kind::count || Kind == aggregate_kind::count_distinct) {
            return std::type_identity<std::int64_t>{};
        } else {
            using value = typename Field::value_type;
            if constexpr (Kind == aggregate_kind::average && requires { typename Field::average_type; })
                return std::type_identity<std::optional<typename Field::average_type>>{};
            else if constexpr (Kind == aggregate_kind::average)
                return std::type_identity<std::optional<double>>{};
            else if constexpr (Kind == aggregate_kind::sum) {
                using total = std::conditional_t<fixed_duration<value> || decimal_value<value>, value,
                    std::conditional_t<std::integral<value>, std::int64_t, double>>;
                return std::type_identity<std::optional<total>>{};
            } else {
                return std::type_identity<std::optional<value>>{};
            }
        }
    }

    using value_type = typename decltype(result_type())::type;
    using operand_type = typename unwrap_optional<value_type>::type;

    template<std::derived_from<window_specification> Window> requires (Kind != aggregate_kind::count_distinct)
    [[nodiscard]] auto over(Window window) const;

    template<class Predicate>
    [[nodiscard]] auto filter(Predicate predicate) const;

    template<class Scope>
    static constexpr bool accepted = Kind == aggregate_kind::count_rows || in_scope<Field, Scope>;

    template<class Scope>
    static consteval projection_term term()
    {
        if constexpr (Kind == aggregate_kind::count_rows)
            return {{}, Kind};
        else if constexpr (Kind == aggregate_kind::count || Kind == aggregate_kind::count_distinct)
            return {projected_column<Scope, Field>(), Kind};
        else
            return {projected_column<Scope, Field>(), Kind, input_domain<typename Field::value_type>()};
    }

    template<class V> requires compatible_operand<operand_type, V>
    auto operator==(V&& value) const { return compare<expression_op::equal>(std::forward<V>(value)); }

    template<class V> requires compatible_operand<operand_type, V>
    auto operator!=(V&& value) const { return compare<expression_op::not_equal>(std::forward<V>(value)); }

    template<class V> requires compatible_operand<operand_type, V>
    auto operator<(V&& value) const { return compare<expression_op::less>(std::forward<V>(value)); }

    template<class V> requires compatible_operand<operand_type, V>
    auto operator<=(V&& value) const { return compare<expression_op::less_equal>(std::forward<V>(value)); }

    template<class V> requires compatible_operand<operand_type, V>
    auto operator>(V&& value) const { return compare<expression_op::greater>(std::forward<V>(value)); }

    template<class V> requires compatible_operand<operand_type, V>
    auto operator>=(V&& value) const { return compare<expression_op::greater_equal>(std::forward<V>(value)); }

    constexpr auto is_null() const requires is_optional<value_type>
    {
        return aggregate_comparison<aggregate_expression, expression_op::is_null>{};
    }

    constexpr auto is_not_null() const requires is_optional<value_type>
    {
        return aggregate_comparison<aggregate_expression, expression_op::is_not_null>{};
    }

    constexpr auto operator==(std::nullopt_t) const requires is_optional<value_type> { return is_null(); }
    constexpr auto operator!=(std::nullopt_t) const requires is_optional<value_type> { return is_not_null(); }

    constexpr auto ascending() const
    {
        return aggregate_ordering<aggregate_expression, sort_direction::ascending>{};
    }

    constexpr auto descending() const
    {
        return aggregate_ordering<aggregate_expression, sort_direction::descending>{};
    }

private:
    template<expression_op Op, class V>
    static auto compare(V&& value)
    {
        return aggregate_comparison<aggregate_expression, Op, operand_type>{
            {}, own_operand<operand_type>(std::forward<V>(value))};
    }
};

template<class T>
concept programmed_aggregate = std::derived_from<T, programmed_aggregate_tag>;

template<class T>
concept aggregate = programmed_aggregate<T> || std::same_as<T, aggregate_expression<T::kind, typename T::field>>;

} // namespace detail

[[nodiscard]] constexpr auto count()
{
    return detail::aggregate_expression<aggregate_kind::count_rows>{};
}

template<detail::typed_field Field>
[[nodiscard]] constexpr auto count(Field)
{
    return detail::aggregate_expression<aggregate_kind::count, Field>{};
}

template<detail::typed_field Field>
[[nodiscard]] constexpr auto count_distinct(Field)
{
    return detail::aggregate_expression<aggregate_kind::count_distinct, Field>{};
}

template<detail::ordered_field Field>
[[nodiscard]] constexpr auto min(Field)
{
    return detail::aggregate_expression<aggregate_kind::minimum, Field>{};
}

template<detail::ordered_field Field>
[[nodiscard]] constexpr auto max(Field)
{
    return detail::aggregate_expression<aggregate_kind::maximum, Field>{};
}

template<detail::typed_field Field> requires (detail::numeric_field<Field> || detail::decimal_value<typename Field::value_type> || detail::fixed_duration<typename Field::value_type>)
[[nodiscard]] constexpr auto sum(Field)
{
    return detail::aggregate_expression<aggregate_kind::sum, Field>{};
}

template<detail::typed_field Field> requires (detail::numeric_field<Field> || detail::fixed_duration<typename Field::value_type>)
[[nodiscard]] constexpr auto avg(Field)
{
    return detail::aggregate_expression<aggregate_kind::average, Field>{};
}

} // namespace refql

#endif // REFQL_AGGREGATE_H
