#ifndef REFQL_ARITHMETIC_H
#define REFQL_ARITHMETIC_H

#include <tuple>
#include <refql/query/aggregate.hpp>

namespace refql::detail {

template<class T> struct scalar_order
{
    T value;
    sort_direction direction;
};

struct scalar_tag
{
    using scalar_expression = void;
    [[nodiscard]] constexpr auto ascending(this auto self)
    { return scalar_order<decltype(self)>{std::move(self), sort_direction::ascending}; }
    [[nodiscard]] constexpr auto descending(this auto self)
    { return scalar_order<decltype(self)>{std::move(self), sort_direction::descending}; }
    [[nodiscard]] constexpr auto is_null(this auto self);
    [[nodiscard]] constexpr auto is_not_null(this auto self);
};

template<class T>
inline constexpr bool computed = std::derived_from<T, scalar_tag>;

template<class Scope, class Child>
consteval bool value_allowed();

template<class Order, class Scope>
concept expression_order = requires(Order order) {
    requires std::same_as<Order, scalar_order<decltype(order.value)>>;
    requires value_allowed<Scope, decltype(order.value)>();
};

template<class Order, class Scope>
concept stored_order = expression_order<Order, Scope> || relationship_order<Order, Scope>;

template<class T>
concept number = numeric_field<T> || (computed<T> && !programmed_aggregate<T> && std::is_arithmetic_v<typename T::value_type>
    && !std::same_as<typename T::value_type, bool>);

template<class T>
consteval aggregate_input scalar_domain()
{
    if constexpr (json_document<T>) return T::binary ? aggregate_input::json_binary : aggregate_input::json_text;
    if constexpr (std::same_as<T, json_kind>) return aggregate_input::json_category;
    if constexpr (std::same_as<T, bool>) return aggregate_input::boolean;
    return input_domain<T>();
}

template<class T>
concept numeric_type = integer_value<T> || std::same_as<T, float> || std::same_as<T, double>;

template<class T>
using number_type = typename unwrap_optional<T>::type;

template<class L, class R>
using numeric_operand = typename std::conditional_t<number<L>, L, R>::value_type;

template<class L, class R>
concept arithmetic_pair = (number<L> || number<R>)
    && ((number<L> && number<R> && std::same_as<typename L::value_type, typename R::value_type>)
        || (number<L> && compatible_operand<typename L::value_type, R>)
        || (number<R> && compatible_operand<typename R::value_type, L>));

template<class T>
inline constexpr bool runtime_scalar = requires { requires T::runtime_shape; };

template<class Scope, class Child>
consteval bool value_allowed()
{
    if constexpr (requires { Scope::template key_type<Child>; } && computed<Child>) {
        if constexpr (Scope::template key_type<Child>) return true;
    }
    if constexpr (computed<Child>)
        return Child::template accepts<Scope>();
    else if constexpr (typed_field<Child>) {
        if constexpr (in_scope<Child, Scope>)
            return allowed_column<Scope>(projected_column<Scope, Child>());
        return false;
    } else
        return true;
}

template<class Scope, class Child>
consteval bool nullable_value()
{
    if constexpr (computed<Child>)
        return Child::template nullable<Scope>();
    else if constexpr (typed_field<Child> && in_scope<Child, Scope>)
        return is_optional<projected_type<Scope, Child>>;
    else
        return false;
}

template<class Scope, class Child>
constexpr void emit_value(value_storage& storage, const Child& child)
{
    if constexpr (computed<Child>)
        child.template emit<Scope>(storage);
    else if constexpr (typed_field<Child>)
        storage.nodes.push_back({value_operation::field, scalar_domain<typename Child::value_type>(),
                         projected_column<Scope, Child>()});
    else if constexpr (!std::same_as<Child, no_operand>)
        storage.nodes.push_back({value_operation::parameter, scalar_domain<Child>()});
}

template<class Child>
void visit_value(const Child& child, auto& bind)
{
    if constexpr (computed<Child>)
        child.visit(bind);
    else if constexpr (!typed_field<Child> && !std::same_as<Child, no_operand>)
        bind(child);
}

// Once a projection owns its tree, keep only the state needed by the
// existing typed writer. Static subexpressions already hold just operands.
template<class T>
auto take_binding(T& item)
{
    if constexpr (requires { std::move(item).take_binding(); })
        return std::move(item).take_binding();
    else
        return std::move(item);
}

struct related_operands : scalar_tag
{
    std::vector<relationship_parameter> values;

    void visit(auto& bind) const
    {
        for (const auto& value : values) bind(value);
    }
};

template<class... Values>
struct operand_pack : scalar_tag
{
    std::tuple<Values...> values;

    void visit(auto& bind) const
    {
        std::apply([&](const auto&... v) { (visit_value(v, bind), ...); }, values);
    }
};

auto take_operands(auto&... items)
{
    return operand_pack<decltype(take_binding(items))...>{{}, {take_binding(items)...}};
}

template<class Left, value_operation Op, class Right = no_operand>
struct arithmetic_expression : scalar_tag
{
    using value_type = numeric_operand<Left, Right>;
    static constexpr bool runtime_shape = runtime_scalar<Left> || runtime_scalar<Right>;
    [[no_unique_address]] Left left;
    [[no_unique_address]] Right right;

    template<class Scope>
    static consteval bool accepts()
    {
        return value_allowed<Scope, Left>() && value_allowed<Scope, Right>();
    }

    template<class Scope>
    static consteval bool nullable()
    {
        return nullable_value<Scope, Left>() || nullable_value<Scope, Right>();
    }

    constexpr std::size_t node_count() const
    {
        if constexpr (std::same_as<Right, no_operand>) return 1 + scalar_size(left);
        else return 1 + scalar_size(left) + scalar_size(right);
    }

    auto take_binding() && requires runtime_shape { return take_operands(left, right); }

    template<class Scope>
    constexpr void emit(value_storage& storage) const
    {
        emit_value<Scope>(storage, left);
        emit_value<Scope>(storage, right);
        storage.nodes.push_back({Op, input_domain<value_type>()});
    }

    void visit(auto& bind) const
    {
        visit_value(left, bind);
        visit_value(right, bind);
    }
};

template<value_operation Op, class L, class R> requires arithmetic_pair<L, R>
constexpr auto calculate(L left, R right)
{
    using V = numeric_operand<L, R>;
    using A = std::conditional_t<number<L>, L, V>;
    using B = std::conditional_t<number<R>, R, V>;
    return arithmetic_expression<A, Op, B>{{}, A{std::move(left)}, B{std::move(right)}};
}

} // namespace refql::detail

namespace refql {

template<class L, class R> requires detail::arithmetic_pair<L, R>
constexpr auto operator+(L left, R right)
{
    return detail::calculate<value_operation::add>(std::move(left), std::move(right));
}

template<class L, class R> requires detail::arithmetic_pair<L, R>
constexpr auto operator-(L left, R right)
{
    return detail::calculate<value_operation::subtract>(std::move(left), std::move(right));
}

template<class L, class R> requires detail::arithmetic_pair<L, R>
constexpr auto operator*(L left, R right)
{
    return detail::calculate<value_operation::multiply>(std::move(left), std::move(right));
}

template<class L, class R> requires detail::arithmetic_pair<L, R>
constexpr auto operator/(L left, R right)
{
    return detail::calculate<value_operation::divide>(std::move(left), std::move(right));
}

template<class L, class R> requires detail::arithmetic_pair<L, R> && std::integral<detail::numeric_operand<L, R>>
constexpr auto operator%(L left, R right)
{
    return detail::calculate<value_operation::modulo>(std::move(left), std::move(right));
}

template<detail::number V> requires std::is_signed_v<typename V::value_type>
constexpr auto operator-(V value)
{
    return detail::arithmetic_expression<V, value_operation::negate>{{}, std::move(value), {}};
}

} // namespace refql

// Expressions whose only template arguments are user entities still need ADL.
namespace refql::detail {
using refql::operator+;
using refql::operator-;
using refql::operator*;
using refql::operator/;
using refql::operator%;
} // namespace refql::detail

#endif // REFQL_ARITHMETIC_H
