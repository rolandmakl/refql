#ifndef REFQL_DYNAMIC_ARITHMETIC_H
#define REFQL_DYNAMIC_ARITHMETIC_H

#include <variant>
#include <refql/query/scalar.hpp>

namespace refql {

template<class Scope> class dynamic_number;

namespace detail {

using numeric_parameter = std::variant<signed char, unsigned char, short, unsigned short, int, unsigned,
                                       long, unsigned long, long long, unsigned long long, float, double>;

// Runtime expressions retain their scope and exact C++ domain. Checking
// the result type once lets every row use the ordinary typed decoder.
template<class Scope, class T>
class resolved_scalar : public scalar_tag
{
    friend class refql::dynamic_number<Scope>;
    value_program nodes_;
    std::vector<numeric_parameter> parameters_;

    resolved_scalar(value_program nodes, std::vector<numeric_parameter> parameters)
        : nodes_(std::move(nodes)), parameters_(std::move(parameters)) {}

public:
    using value_type = number_type<T>;

    template<typed_field F> requires in_scope<F, Scope> && std::same_as<projected_type<Scope, F>, T>
    explicit resolved_scalar(F)
        : nodes_{{value_operation::field, scalar_domain<value_type>(), projected_column<Scope, F>()}} {}

    static constexpr bool compact = false;
    static constexpr bool runtime_shape = true;

    template<class S>
    static consteval bool accepts()
    {
        if constexpr (requires { typename S::stored_scope; })
            if constexpr (accepts<typename S::stored_scope>()) return true;
        return std::derived_from<S, Scope> || (S::size == 1 && Scope::size == 1 &&
            std::same_as<Scope, single_scope<typename S::template source_at<0>::entity_type, unqualified>>);
    }

    template<class S>
    static consteval bool nullable() { return is_optional<T>; }

    template<class S>
    static consteval calculation describe()
    {
        return {.operation = arithmetic_op::expression, .domain = scalar_domain<value_type>()};
    }

    template<class S>
    void emit(value_storage& output) const { output.nodes.append_range(nodes_); }

    void visit(auto& bind) const
    {
        for (const auto& value : parameters_)
            std::visit(bind, value);
    }
};

template<class Scope>
struct numeric_operations
{
    template<numeric_type T>
    [[nodiscard]] auto cast(this auto self) -> result<dynamic_number<Scope>>
    {
        auto expr = std::move(self).numeric();
        if (!expr) return refql::unexpected(std::move(expr.error()));
        return std::move(*expr).template convert<T>();
    }

    [[nodiscard]] auto add(this auto self, auto rhs)
    { return std::move(self).combine(value_operation::add, std::move(rhs)); }
    [[nodiscard]] auto subtract(this auto self, auto rhs)
    { return std::move(self).combine(value_operation::subtract, std::move(rhs)); }
    [[nodiscard]] auto multiply(this auto self, auto rhs)
    { return std::move(self).combine(value_operation::multiply, std::move(rhs)); }
    [[nodiscard]] auto divide(this auto self, auto rhs)
    { return std::move(self).combine(value_operation::divide, std::move(rhs)); }
    [[nodiscard]] auto modulo(this auto self, auto rhs)
    { return std::move(self).combine(value_operation::modulo, std::move(rhs)); }
    [[nodiscard]] auto negate(this auto self) -> result<dynamic_number<Scope>>
    {
        auto expr = std::move(self).numeric();
        if (!expr) return refql::unexpected(std::move(expr.error()));
        return std::move(*expr).negative();
    }
};

} // namespace detail

template<class Scope>
class dynamic_number : public detail::numeric_operations<Scope>
{
    friend struct detail::numeric_operations<Scope>;
    value_program nodes_;
    std::vector<detail::numeric_parameter> parameters_;
    detail::numeric_parameter sample_;
    bool nullable_;

    static auto invalid()
    {
        return refql::unexpected(error{-1, -1, "incompatible numeric type or nullability", "expression"});
    }

    result<dynamic_number> negative() &&
    {
        if (!std::visit([](auto v) { return std::is_signed_v<decltype(v)>; }, sample_))
            return invalid();
        nodes_.push_back({value_operation::negate, domain()});
        return std::move(*this);
    }

    template<class V>
    dynamic_number convert() &&
    {
        sample_.template emplace<V>();
        nodes_.push_back({value_operation::convert, detail::scalar_domain<V>(), {}, 1});
        return std::move(*this);
    }

public:
    template<detail::numeric_field F> requires detail::in_scope<F, Scope>
    explicit dynamic_number(F)
        : nodes_{{value_operation::field, detail::scalar_domain<typename F::value_type>(),
                  detail::projected_column<Scope, F>()}},
          sample_(std::in_place_type<typename F::value_type>),
          nullable_(detail::is_optional<detail::projected_type<Scope, F>>) {}

    [[nodiscard]] bool nullable() const noexcept { return nullable_; }
    [[nodiscard]] aggregate_input domain() const
    {
        return std::visit([](auto v) { return detail::scalar_domain<decltype(v)>(); }, sample_);
    }

    [[nodiscard]] result<dynamic_number> numeric() && { return std::move(*this); }

    template<class T> requires detail::numeric_type<detail::number_type<T>>
    [[nodiscard]] auto as(this auto self) -> result<detail::resolved_scalar<Scope, T>>
    {
        if (!std::holds_alternative<detail::number_type<T>>(self.sample_) || self.nullable_ != detail::is_optional<T>)
            return invalid();
        return detail::resolved_scalar<Scope, T>(std::move(self.nodes_), std::move(self.parameters_));
    }

    [[nodiscard]] result<dynamic_number> combine(value_operation op, auto rhs) &&
    {
        if (op < value_operation::add || op > value_operation::modulo
            || (op == value_operation::modulo && domain() >= aggregate_input::real32))
            return invalid();
        if constexpr (requires { { std::move(rhs).numeric() } -> std::same_as<result<dynamic_number>>; }) {
            auto right = std::move(rhs).numeric();
            if (!right) return refql::unexpected(std::move(right.error()));
            if (right->sample_.index() != sample_.index()) return invalid();
            nodes_.append_range(right->nodes_);
            parameters_.append_range(right->parameters_);
            nullable_ |= right->nullable_;
        } else {
            auto ok = std::visit([&]<class V>(V) {
                if constexpr (detail::compatible_operand<V, decltype(rhs)>) {
                    parameters_.emplace_back(std::in_place_type<V>, rhs);
                    return true;
                }
                return false;
            }, sample_);
            if (!ok) return invalid();
            nodes_.push_back({value_operation::parameter, domain()});
        }
        nodes_.push_back({op, domain()});
        return std::move(*this);
    }
};

} // namespace refql

#endif // REFQL_DYNAMIC_ARITHMETIC_H
