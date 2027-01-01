#ifndef REFQL_REDUCTION_H
#define REFQL_REDUCTION_H

#include <refql/query/scalar.hpp>

namespace refql::detail {

template<class Scope>
consteval auto row_scope()
{
    if constexpr (grouped_scope<Scope>) return std::type_identity<typename Scope::input_scope>{};
    else return std::type_identity<Scope>{};
}

template<class Scope>
using row_scope_t = typename decltype(row_scope<Scope>())::type;

// An aggregate is a leaf in a grouped expression. Its argument and FILTER
// each have a separate, pre-group row scope and their own parameter order.
template<aggregate_kind Kind, class Input, class Filter = no_operand>
struct reduction : scalar_tag, programmed_aggregate_tag
{
    static constexpr auto kind = Kind;
    static constexpr bool runtime_shape = true;
    using basic = aggregate_expression<Kind, Input>;
    using output = typename basic::value_type;
    using value_type = typename basic::operand_type;
    [[no_unique_address]] Input input;
    [[no_unique_address]] Filter test;

    template<class S>
    static consteval bool valid_input()
    {
        if constexpr (computed<Input>) return Input::template accepts<S>();
        else return basic::template accepted<S>;
    }

    template<class S>
    static constexpr bool accepted = valid_input<row_scope_t<S>>() && value_allowed<row_scope_t<S>, Filter>();

    template<class S>
    static consteval bool accepts() { return grouped_scope<S> && accepted<S>; }

    template<class S>
    static consteval bool nullable() { return is_optional<output>; }

    template<class S>
    static consteval projection_term term()
    {
        projection_term t{};
        if constexpr (computed<Input>) {
            t.aggregate = Kind;
            t.input = scalar_domain<typename Input::value_type>();
        } else
            t = basic::template term<S>();
        t.domain = scalar_domain<value_type>();
        return t;
    }

    template<class S>
    void emit(value_storage& storage) const
    {
        using scope = row_scope_t<S>;
        auto& expr = storage.conditions.emplace_back();
        expr.test = relationship_test::reduction;
        expr.reduction = term<scope>();
        auto append = [&](const auto& child) {
            value_storage tmp;
            tmp.nodes.reserve(scalar_size(child));
            child.template emit<scope>(tmp);
            auto& shape = expr.nested.emplace_back();
            shape.test = relationship_test::scalar;
            shape.scalar = std::move(tmp.nodes);
            shape.nested = std::move(tmp.conditions);
        };
        if constexpr (requires { typename Input::average_type; }) expr.reduction.mode = input.mode;
        if constexpr (computed<Input>) append(input);
        else expr.reduction.domain = aggregate_input::none;
        if constexpr (!std::same_as<Filter, no_operand>) append(test);
        storage.nodes.push_back({value_operation::reduction, scalar_domain<value_type>()});
    }

    auto take_binding() && { return take_operands(input, test); }

    void visit(auto& bind) const
    {
        visit_value(input, bind);
        visit_value(test, bind);
    }

    template<row_condition P> requires std::same_as<Filter, no_operand>
    [[nodiscard]] auto filter(this auto self, P predicate)
    {
        auto check = condition(std::move(predicate));
        return reduction<Kind, Input, decltype(check)>{{}, {}, std::move(self.input), std::move(check)};
    }

    template<std::derived_from<window_specification> W> requires (Kind != aggregate_kind::count_distinct)
    [[nodiscard]] auto over(this auto self, W window);
};

template<aggregate_kind Kind, class Field>
template<class P>
auto aggregate_expression<Kind, Field>::filter(P predicate) const
{
    using input = std::conditional_t<std::is_void_v<Field>, no_operand, Field>;
    return reduction<Kind, input>{}.filter(std::move(predicate));
}

template<class T>
concept row_value = computed<T> && !programmed_aggregate<T>;

template<aggregate_kind Kind, row_value T>
auto reduce(T input)
{
    return reduction<Kind, T>{{}, {}, std::move(input), {}};
}

} // namespace refql::detail

namespace refql {

template<detail::row_value T>
[[nodiscard]] auto count(T value) { return detail::reduce<aggregate_kind::count>(std::move(value)); }

template<detail::row_value T>
[[nodiscard]] auto count_distinct(T value) { return detail::reduce<aggregate_kind::count_distinct>(std::move(value)); }

template<detail::row_value T> requires (!std::same_as<typename T::value_type, bool>)
[[nodiscard]] auto min(T value) { return detail::reduce<aggregate_kind::minimum>(std::move(value)); }

template<detail::row_value T> requires (!std::same_as<typename T::value_type, bool>)
[[nodiscard]] auto max(T value) { return detail::reduce<aggregate_kind::maximum>(std::move(value)); }

template<detail::row_value T> requires (detail::number<T> || detail::decimal_value<typename T::value_type> || detail::fixed_duration<typename T::value_type>)
[[nodiscard]] auto sum(T value) { return detail::reduce<aggregate_kind::sum>(std::move(value)); }

template<detail::row_value T> requires (detail::number<T> || detail::fixed_duration<typename T::value_type>)
[[nodiscard]] auto avg(T value) { return detail::reduce<aggregate_kind::average>(std::move(value)); }

} // namespace refql

#endif // REFQL_REDUCTION_H
