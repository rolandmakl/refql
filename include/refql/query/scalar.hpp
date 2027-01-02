#ifndef REFQL_SCALAR_H
#define REFQL_SCALAR_H

#include <refql/query/arithmetic.hpp>

namespace refql::detail {

template<class T>
concept scalar_item = computed<std::remove_cvref_t<T>> || typed_field<std::remove_cvref_t<T>>;

template<class T>
consteval auto scalar_type()
{
    using U = std::remove_cvref_t<T>;
    if constexpr (scalar_item<T>)
        return std::type_identity<typename U::value_type>{};
    else if constexpr (text_operand<T>)
        return std::type_identity<std::string>{};
    else
        return std::type_identity<U>{};
}

template<class T>
using scalar_type_t = typename decltype(scalar_type<T>())::type;

template<class T>
concept scalar_type_supported = owning_document<T> || std::same_as<T, json_kind> || decimal_value<T> || temporal<T> || numeric_type<T> || std::same_as<T, bool> || std::same_as<T, std::string>;

template<class V, class A>
concept scalar_argument = (scalar_item<A> && std::same_as<V, scalar_type_t<A>>)
    || (!scalar_item<A> && compatible_operand<V, A>);

template<class V, class A> requires scalar_argument<V, A>
constexpr auto scalar_operand(A&& a)
{
    if constexpr (scalar_item<A>) return std::forward<A>(a);
    else return own_operand<V>(std::forward<A>(a));
}

template<class T>
concept scalar_bool = computed<std::remove_cvref_t<T>> && std::same_as<scalar_type_t<T>, bool>;

template<class T>
concept row_condition = predicate<T> || scalar_bool<T> || requires(const T& p, relationship_condition& c) {
    p.describe_condition(c);
};

// An ordinary predicate keeps its linked predicate tree, including IN,
// qualified columns and relationships. CASE supplies its own predicate scope.
template<class P>
struct condition_value : scalar_tag
{
    P predicate;
    using value_type = bool;
    static constexpr bool runtime_shape = true;

    template<class S>
    static consteval bool accepts()
    {
        if constexpr (detail::predicate<P>) return predicate_for<P, S>;
        else return std::constructible_from<dynamic_predicate<typename S::template source_at<0>::entity_type,
            typename S::template source_at<0>::role_type, S>, P>;
    }

    template<class S>
    static consteval bool nullable() { return true; }

    template<class S>
    void emit(value_storage& storage) const
    {
        auto& test = storage.conditions.emplace_back();
        if constexpr (detail::predicate<P>) {
            std::size_t slot = 0;
            P::template describe<S>(test.predicate, slot);
        } else {
            using D = dynamic_predicate<typename S::template source_at<0>::entity_type,
                                        typename S::template source_at<0>::role_type, S>;
            if constexpr (std::same_as<D, P>) predicate.describe_condition(test);
            else D(predicate).describe_condition(test);
        }
        storage.nodes.push_back({value_operation::predicate, aggregate_input::boolean});
    }

    auto take_binding() && requires requires { std::move(predicate).take_condition_operands(); }
    {
        using operands = decltype(std::move(predicate).take_condition_operands());
        return condition_value<operands>{{}, std::move(predicate).take_condition_operands()};
    }

    void visit(auto& bind) const
    {
        auto capture = [&](auto, const auto& operand) { bind(operand); };
        if constexpr (detail::predicate<P>) predicate.visit(capture);
        else predicate.visit_bound(capture);
    }
};

template<row_condition P>
constexpr auto condition(P p)
{
    if constexpr (scalar_bool<P>) return p;
    else return condition_value<P>{{}, std::move(p)};
}

template<value_operation Op, class V, class... A>
struct scalar_function : scalar_tag
{
    using value_type = V;
    static constexpr bool runtime_shape = (runtime_scalar<A> || ...);
    std::tuple<A...> args;

    template<class S>
    static consteval bool accepts() { return (value_allowed<S, A>() && ...); }

    template<class S>
    static consteval bool nullable()
    {
        using enum value_operation;
        if constexpr (Op == coalesce) return (nullable_value<S, A>() && ...);
        if constexpr (Op == nullif) return true;
        if constexpr (Op == is_null || Op == is_not_null) return false;
        if constexpr (Op == conditional) {
            if constexpr (sizeof...(A) % 2 == 0) return true;
            constexpr bool optional[]{nullable_value<S, A>()...};
            for (std::size_t i = 1; i < sizeof...(A); i += 2)
                if (optional[i]) return true;
            return optional[sizeof...(A) - 1];
        }
        return (nullable_value<S, A>() || ...);
    }

    constexpr std::size_t node_count() const
    {
        return std::apply([](const auto&... a) { return (std::size_t{1} + ... + scalar_size(a)); }, args);
    }

    auto take_binding() && requires runtime_shape
    {
        return std::apply([](auto&... a) { return take_operands(a...); }, args);
    }

    template<class S>
    constexpr void emit(value_storage& storage) const
    {
        std::apply([&](const auto&... a) { (emit_value<S>(storage, a), ...); }, args);
        storage.nodes.push_back({Op, scalar_domain<V>(), {}, sizeof...(A)});
    }

    void visit(auto& bind) const
    {
        std::apply([&](const auto&... a) { (visit_value(a, bind), ...); }, args);
    }

    template<row_condition P, class B>
        requires (Op == value_operation::conditional && sizeof...(A) % 2 == 0) && scalar_argument<V, B>
    constexpr auto when(this auto self, P test, B&& branch)
    {
        auto cond = condition(std::move(test));
        auto value = scalar_operand<V>(std::forward<B>(branch));
        return scalar_function<Op, V, A..., decltype(cond), decltype(value)>{{},
            std::tuple_cat(std::move(self.args), std::tuple{std::move(cond), std::move(value)})};
    }

    template<class B>
        requires (Op == value_operation::conditional && sizeof...(A) % 2 == 0) && scalar_argument<V, B>
    constexpr auto otherwise(this auto self, B&& fallback)
    {
        auto value = scalar_operand<V>(std::forward<B>(fallback));
        return scalar_function<Op, V, A..., decltype(value)>{{},
            std::tuple_cat(std::move(self.args), std::tuple{std::move(value)})};
    }
};

template<value_operation Op, class V, class... A>
constexpr auto function(A... args)
{
    return scalar_function<Op, V, A...>{{}, {std::move(args)...}};
}

template<value_operation Op, class V, class... A>
constexpr auto homogeneous(A&&... args)
{
    return function<Op, V>(scalar_operand<V>(std::forward<A>(args))...);
}

template<class L, class R>
using comparison_type = std::conditional_t<scalar_item<L>, scalar_type_t<L>, scalar_type_t<R>>;

template<class L, class R>
concept comparable_values = (computed<std::remove_cvref_t<L>> || computed<std::remove_cvref_t<R>>)
    && (!json_document<comparison_type<L, R>>)
    && (!count_item<std::remove_cvref_t<L>> || scalar_item<R>)
    && scalar_argument<comparison_type<L, R>, L> && scalar_argument<comparison_type<L, R>, R>;

template<value_operation Op, class L, class R>
constexpr auto compare_values(L&& l, R&& r)
{
    using V = comparison_type<L, R>;
    return function<Op, bool>(scalar_operand<V>(std::forward<L>(l)), scalar_operand<V>(std::forward<R>(r)));
}

template<class L, class R> requires comparable_values<L, R>
constexpr auto operator==(L&& left, R&& right)
{
    return compare_values<value_operation::equal>(std::forward<L>(left), std::forward<R>(right));
}

template<class L, class R> requires comparable_values<L, R>
constexpr auto operator!=(L&& left, R&& right)
{
    return compare_values<value_operation::not_equal>(std::forward<L>(left), std::forward<R>(right));
}

template<class L, class R> requires comparable_values<L, R>
constexpr auto operator<(L&& left, R&& right)
{
    return compare_values<value_operation::less>(std::forward<L>(left), std::forward<R>(right));
}

template<class L, class R> requires comparable_values<L, R>
constexpr auto operator<=(L&& left, R&& right)
{
    return compare_values<value_operation::less_equal>(std::forward<L>(left), std::forward<R>(right));
}

template<class L, class R> requires comparable_values<L, R>
constexpr auto operator>(L&& left, R&& right)
{
    return compare_values<value_operation::greater>(std::forward<L>(left), std::forward<R>(right));
}

template<class L, class R> requires comparable_values<L, R>
constexpr auto operator>=(L&& left, R&& right)
{
    return compare_values<value_operation::greater_equal>(std::forward<L>(left), std::forward<R>(right));
}

constexpr auto scalar_tag::is_null(this auto self)
{ return function<value_operation::is_null, bool>(std::move(self)); }
constexpr auto scalar_tag::is_not_null(this auto self)
{ return function<value_operation::is_not_null, bool>(std::move(self)); }

template<row_condition L, row_condition R> requires (scalar_bool<L> || scalar_bool<R>)
constexpr auto operator&&(L l, R r)
{ return function<value_operation::logical_and, bool>(condition(std::move(l)), condition(std::move(r))); }

template<row_condition L, row_condition R> requires (scalar_bool<L> || scalar_bool<R>)
constexpr auto operator||(L l, R r)
{ return function<value_operation::logical_or, bool>(condition(std::move(l)), condition(std::move(r))); }

template<scalar_bool P>
constexpr auto operator!(P p) { return function<value_operation::logical_not, bool>(std::move(p)); }

} // namespace refql::detail

namespace refql {

template<detail::scalar_item First, class... Rest>
    requires (sizeof...(Rest) > 0) && detail::scalar_type_supported<typename First::value_type>
          && (detail::scalar_argument<typename First::value_type, Rest> && ...)
[[nodiscard]] constexpr auto coalesce(First first, Rest&&... rest)
{
    return detail::homogeneous<value_operation::coalesce, typename First::value_type>(
        std::move(first), std::forward<Rest>(rest)...);
}

template<detail::scalar_item First, class Second>
    requires detail::scalar_type_supported<typename First::value_type>
          && (!detail::json_document<typename First::value_type>)
          && detail::scalar_argument<typename First::value_type, Second>
[[nodiscard]] constexpr auto nullif(First first, Second&& second)
{
    return detail::homogeneous<value_operation::nullif, typename First::value_type>(
        std::move(first), std::forward<Second>(second));
}

template<detail::row_condition P, class B> requires detail::scalar_type_supported<detail::scalar_type_t<B>>
[[nodiscard]] constexpr auto case_when(P test, B&& branch)
{
    using V = detail::scalar_type_t<B>;
    return detail::function<value_operation::conditional, V>(
        detail::condition(std::move(test)), detail::scalar_operand<V>(std::forward<B>(branch)));
}

template<detail::numeric_type V, detail::number A>
[[nodiscard]] constexpr auto cast(A value)
{ return detail::function<value_operation::convert, V>(std::move(value)); }

template<class A> concept text_expression = detail::scalar_item<A> && std::same_as<typename A::value_type, std::string>;

template<text_expression A>
[[nodiscard]] constexpr auto lower(A a) { return detail::function<value_operation::lower, std::string>(std::move(a)); }
template<text_expression A>
[[nodiscard]] constexpr auto upper(A a) { return detail::function<value_operation::upper, std::string>(std::move(a)); }
template<text_expression A>
[[nodiscard]] constexpr auto length(A a) { return detail::function<value_operation::length, std::int64_t>(std::move(a)); }
template<text_expression A>
[[nodiscard]] constexpr auto trim(A a) { return detail::function<value_operation::trim, std::string>(std::move(a)); }

template<class... A> requires (sizeof...(A) >= 2) && (detail::scalar_item<A> || ...)
    && (detail::scalar_argument<std::string, A> && ...)
[[nodiscard]] constexpr auto concat(A&&... a)
{ return detail::homogeneous<value_operation::concat, std::string>(std::forward<A>(a)...); }

template<text_expression A, class... I> requires (sizeof...(I) == 1 || sizeof...(I) == 2)
    && (detail::scalar_argument<int, I> && ...)
[[nodiscard]] constexpr auto substring(A a, I&&... offsets)
{
    return detail::function<value_operation::substring, std::string>(
        std::move(a), detail::scalar_operand<int>(std::forward<I>(offsets))...);
}

template<text_expression A, class B, class C>
    requires detail::scalar_argument<std::string, B> && detail::scalar_argument<std::string, C>
[[nodiscard]] constexpr auto replace(A a, B&& pattern, C&& replacement)
{
    return detail::homogeneous<value_operation::replace, std::string>(
        std::move(a), std::forward<B>(pattern), std::forward<C>(replacement));
}

template<detail::number A>
[[nodiscard]] constexpr auto abs(A a) { return detail::function<value_operation::absolute, typename A::value_type>(std::move(a)); }

template<class A>
concept real_expression = detail::number<A> && std::floating_point<typename A::value_type>;

template<real_expression A>
[[nodiscard]] constexpr auto floor(A a) { return detail::function<value_operation::floor, typename A::value_type>(std::move(a)); }
template<real_expression A>
[[nodiscard]] constexpr auto ceil(A a) { return detail::function<value_operation::ceil, typename A::value_type>(std::move(a)); }
template<real_expression A, class I = int> requires detail::scalar_argument<int, I>
[[nodiscard]] constexpr auto round(A a, I digits = 0)
{
    return detail::function<value_operation::round, typename A::value_type>(
        std::move(a), detail::scalar_operand<int>(std::move(digits)));
}

} // namespace refql

#endif // REFQL_SCALAR_H
