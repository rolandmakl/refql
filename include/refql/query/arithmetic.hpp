#ifndef REFQL_ARITHMETIC_H
#define REFQL_ARITHMETIC_H

#include <tuple>
#include <refql/query/aggregate.hpp>

namespace refql::detail {

template<numeric_field Left, arithmetic_op Op, class Right>
struct arithmetic_expression
{
    using field = Left;
    using value_type = typename Left::value_type;
    static constexpr bool parameter = !typed_field<Right>;
    [[no_unique_address]] Right right;

    template<class Scope>
    static consteval bool accepts()
    {
        if constexpr (!in_scope<Left, Scope>)
            return false;
        else if constexpr (parameter)
            return allowed_column<Scope>(projected_column<Scope, Left>());
        else if constexpr (in_scope<Right, Scope>)
            return allowed_column<Scope>(projected_column<Scope, Left>())
                && allowed_column<Scope>(projected_column<Scope, Right>());
        return false;
    }

    template<class Scope>
    static consteval calculation describe()
    {
        calculation term{Op, projected_column<Scope, Left>(), {}, parameter, input_domain<value_type>()};
        if constexpr (!parameter)
            term.right = projected_column<Scope, Right>();
        return term;
    }

    template<class Scope>
    static consteval bool nullable()
    {
        if constexpr (parameter)
            return is_optional<projected_type<Scope, Left>>;
        else
            return is_optional<projected_type<Scope, Left>> || is_optional<projected_type<Scope, Right>>;
    }

    void visit(auto& bind) const
    {
        if constexpr (parameter)
            bind(right);
    }
};

template<class T>
inline constexpr bool computed = false;

template<class L, arithmetic_op Op, class R>
inline constexpr bool computed<arithmetic_expression<L, Op, R>> = true;

template<class L, class R>
concept arithmetic_pair = numeric_field<L> && (compatible_operand<typename L::value_type, R>
    || (typed_field<R> && std::same_as<typename L::value_type, typename R::value_type>));

template<arithmetic_op Op, class L, class R> requires arithmetic_pair<L, R>
constexpr auto calculate(L, R right)
{
    if constexpr (typed_field<R>)
        return arithmetic_expression<L, Op, R>{right};
    else
        return arithmetic_expression<L, Op, typename L::value_type>{typename L::value_type{right}};
}

// Only expressions with parameters contribute runtime values to the SELECT list.
template<class... Items>
struct projection_operands
{
    std::tuple<Items...> items;
    void visit(auto& bind) const
    {
        auto operand = [&]<class I>(const I& item) {
            if constexpr (computed<I>)
                item.visit(bind);
        };
        std::apply([&](const auto&... item) { (operand(item), ...); }, items);
    }
};

} // namespace refql::detail

namespace refql {

template<class L, class R> requires detail::arithmetic_pair<L, R>
constexpr auto operator+(L left, R right)
{
    return detail::calculate<arithmetic_op::add>(left, right);
}

template<class L, class R> requires detail::arithmetic_pair<L, R>
constexpr auto operator-(L left, R right)
{
    return detail::calculate<arithmetic_op::subtract>(left, right);
}

template<class L, class R> requires detail::arithmetic_pair<L, R>
constexpr auto operator*(L left, R right)
{
    return detail::calculate<arithmetic_op::multiply>(left, right);
}

template<class L, class R> requires detail::arithmetic_pair<L, R>
constexpr auto operator/(L left, R right)
{
    return detail::calculate<arithmetic_op::divide>(left, right);
}

} // namespace refql

#endif // REFQL_ARITHMETIC_H
