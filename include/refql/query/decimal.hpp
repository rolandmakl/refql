#ifndef REFQL_QUERY_DECIMAL_H
#define REFQL_QUERY_DECIMAL_H

#include <refql/query/reduction.hpp>

namespace refql::detail {

template<decimal_op Op, class L, class R>
concept decimal_expression_pair = (scalar_item<L> || scalar_item<R>)
    && decimal_pair<Op, scalar_type_t<L>, scalar_type_t<R>>;

template<class T> concept decimal_item = scalar_item<T> && decimal_value<scalar_type_t<T>>;

template<value_operation Op, class Out, class... Args>
struct decimal_function : scalar_function<Op, Out, Args...>
{
    static constexpr bool runtime_shape = true;
    rounding mode;

    template<class S>
    constexpr void emit(value_storage& storage) const
    {
        scalar_function<Op, Out, Args...>::template emit<S>(storage);
        storage.nodes.back().mode = mode;
    }

    auto take_binding() &&
    {
        return std::apply([](auto&... a) { return take_operands(a...); }, this->args);
    }
};

template<decimal_op Op, unsigned S, class L, class R>
constexpr auto decimal_binary(L a, R b, rounding mode)
{
    using output = decimal_output<Op, S, scalar_type_t<L>, scalar_type_t<R>>;
    constexpr auto op = value_operation(unsigned(value_operation::decimal_add) + unsigned(Op));
    if constexpr (Op == decimal_op::add || Op == decimal_op::subtract)
        return function<op, output>(std::move(a), std::move(b));
    else
        return decimal_function<op, output, L, R>{{{}, {std::move(a), std::move(b)}}, mode};
}

template<class T, unsigned S>
struct decimal_average_input : scalar_tag
{
    using value_type = scalar_type_t<T>;
    using average_type = fixed_point<S, typename value_type::currency>;
    T input;
    rounding mode;
    template<class Scope> static consteval bool accepts() { return value_allowed<Scope, T>(); }
    template<class Scope> constexpr void emit(value_storage& storage) const { emit_value<Scope>(storage, input); }
    std::size_t node_count() const { return scalar_size(input); }
    void visit(auto& bind) const { visit_value(input, bind); }
};

} // namespace refql::detail

namespace refql {

template<class L, class R> requires detail::decimal_expression_pair<detail::decimal_op::add, L, R>
constexpr auto operator+(L a, R b)
{
    constexpr auto scale = std::max(detail::scalar_type_t<L>::scale, detail::scalar_type_t<R>::scale);
    return detail::decimal_binary<detail::decimal_op::add, scale>(std::move(a), std::move(b), rounding::exact);
}

template<class L, class R> requires detail::decimal_expression_pair<detail::decimal_op::subtract, L, R>
constexpr auto operator-(L a, R b)
{
    constexpr auto scale = std::max(detail::scalar_type_t<L>::scale, detail::scalar_type_t<R>::scale);
    return detail::decimal_binary<detail::decimal_op::subtract, scale>(std::move(a), std::move(b), rounding::exact);
}

template<class L, class R> requires detail::decimal_expression_pair<detail::decimal_op::multiply, L, R>
    && (detail::decimal_traits<detail::scalar_type_t<L>>::scale + detail::decimal_traits<detail::scalar_type_t<R>>::scale <= 18)
constexpr auto operator*(L a, R b)
{
    constexpr auto scale = detail::decimal_traits<detail::scalar_type_t<L>>::scale
                         + detail::decimal_traits<detail::scalar_type_t<R>>::scale;
    return detail::function<value_operation::decimal_multiply,
        detail::decimal_output<detail::decimal_op::multiply, scale, detail::scalar_type_t<L>, detail::scalar_type_t<R>>>(
            std::move(a), std::move(b));
}

template<detail::decimal_item T>
constexpr auto operator-(T a)
{ return detail::function<value_operation::negate, detail::scalar_type_t<T>>(std::move(a)); }

template<detail::decimal_item T>
constexpr auto abs(T a)
{ return detail::function<value_operation::absolute, detail::scalar_type_t<T>>(std::move(a)); }

template<unsigned S, class L, class R> requires (S <= 18 && detail::decimal_expression_pair<detail::decimal_op::multiply, L, R>)
constexpr auto multiply(L a, R b, rounding mode = rounding::exact)
{ return detail::decimal_binary<detail::decimal_op::multiply, S>(std::move(a), std::move(b), mode); }

template<unsigned S, class L, class R> requires (S <= 18 && detail::decimal_expression_pair<detail::decimal_op::divide, L, R>)
constexpr auto divide(L a, R b, rounding mode = rounding::exact)
{ return detail::decimal_binary<detail::decimal_op::divide, S>(std::move(a), std::move(b), mode); }

template<unsigned S, detail::decimal_item T> requires (S <= 18)
constexpr auto rescale(T a, rounding mode = rounding::exact)
{
    using out = detail::fixed_point<S, typename detail::scalar_type_t<T>::currency>;
    return detail::decimal_function<value_operation::decimal_rescale, out, T>{{{}, {std::move(a)}}, mode};
}

template<unsigned S, detail::decimal_item T> requires (S <= 18 && !detail::programmed_aggregate<T>)
auto avg(T a, rounding mode = rounding::exact)
{
    return detail::reduce<aggregate_kind::average>(detail::decimal_average_input<T, S>{{}, std::move(a), mode});
}

namespace detail {
using refql::operator+;
using refql::operator-;
using refql::operator*;
}

} // namespace refql

#endif // REFQL_QUERY_DECIMAL_H
