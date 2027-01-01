#ifndef REFQL_DYNAMIC_ARITHMETIC_H
#define REFQL_DYNAMIC_ARITHMETIC_H

#include <variant>
#include <refql/query/scalar.hpp>

namespace refql {

template<class Scope> class dynamic_number;

namespace detail {

using numeric_parameter = std::variant<signed char, unsigned char, short, unsigned short, int, unsigned,
                                       long, unsigned long, long long, unsigned long long, float, double,
                                       std::chrono::sys_days, std::chrono::sys_seconds, time_of_day,
                                       std::chrono::sys_time<std::chrono::milliseconds>,
                                       std::chrono::sys_time<std::chrono::microseconds>,
                                       std::chrono::days, std::chrono::hours, std::chrono::minutes,
                                       std::chrono::seconds, std::chrono::milliseconds, std::chrono::microseconds>;

template<class F>
concept arithmetic_field = numeric_field<F> || (typed_field<F> && temporal<typename F::value_type>);

struct numeric_bindings : scalar_tag
{
    std::vector<numeric_parameter> parameters;

    void visit(auto& bind) const
    {
        // A numeric-only ADL writer need not implement every clock codec.
        for (const auto& value : parameters) {
            std::visit([&]<class T>(const T& v) {
                if constexpr (temporal<T>) bind(relationship_parameter{v});
                else bind(v);
            }, value);
        }
    }
};

// Runtime expressions retain their scope and exact C++ domain. Checking
// the result type once lets every row use the ordinary typed decoder.
template<class Scope, class T>
class resolved_scalar : public scalar_tag
{
    friend class refql::dynamic_number<Scope>;
    // A runtime-resolved field is a single coordinate. Only a composed
    // dynamic_number needs to carry a node buffer into a projection.
    column_ref field_{std::dynamic_extent, 0};
    value_program nodes_;
    numeric_bindings bindings_;

    resolved_scalar(value_program nodes, std::vector<numeric_parameter> parameters)
        : nodes_(std::move(nodes)), bindings_{{}, std::move(parameters)} {}

public:
    using value_type = number_type<T>;

    template<typed_field F> requires in_scope<F, Scope> && std::same_as<projected_type<Scope, F>, T>
    explicit resolved_scalar(F)
        : field_(projected_column<Scope, F>()) {}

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

    std::size_t node_count() const { return field_.source_index == column_ref::computed ? nodes_.size() : 1; }

    template<class S>
    void emit(value_storage& output) const
    {
        if (field_.source_index == column_ref::computed)
            output.nodes.append_range(nodes_);
        else
            output.nodes.push_back({value_operation::field, scalar_domain<value_type>(), field_});
    }

    template<class S>
    void project_into(value_storage& output) &&
    {
        if (field_.source_index == column_ref::computed && nodes_.resource() == output.nodes.resource())
            output.nodes = std::move(nodes_);
        else
            emit<S>(output);
    }

    auto take_binding() && { return std::move(bindings_); }
    void visit(auto& bind) const { bindings_.visit(bind); }
};

template<class Scope>
struct numeric_operations
{
    template<numeric_type T>
    [[nodiscard]] auto cast(this auto self) -> result<dynamic_number<Scope>>
    {
        auto expr = std::move(self).numeric();
        if (!expr) return refql::unexpected(std::move(expr.error()));
        if (sql::ast::temporal_domain(expr->domain()))
            return refql::unexpected(error{-1, -1, "use a temporal conversion", "expression"});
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

    bool temporal_combine(value_operation& op, aggregate_input right)
    {
        if (op != value_operation::add && op != value_operation::subtract) return false;
        op = op == value_operation::add ? value_operation::temporal_add : value_operation::temporal_subtract;
        auto output = sql::ast::temporal_result(op, domain(), right);
        if (output == aggregate_input::none) return false;
        template for (constexpr auto i : std::views::iota(0u, unsigned(std::variant_size_v<detail::numeric_parameter>))) {
            using V = std::variant_alternative_t<i, detail::numeric_parameter>;
            if constexpr (detail::temporal<V>) {
                if (detail::scalar_domain<V>() == output) {
                    sample_.template emplace<V>();
                    return true;
                }
            }
        }
        return false;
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
    template<detail::arithmetic_field F> requires detail::in_scope<F, Scope>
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

    template<class T> requires (detail::numeric_type<detail::number_type<T>> || detail::temporal<detail::number_type<T>>)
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
            if (sql::ast::temporal_domain(domain()) || sql::ast::temporal_domain(right->domain())) {
                if (!temporal_combine(op, right->domain())) return invalid();
            } else if (right->sample_.index() != sample_.index()) return invalid();
            nodes_.reserve_append(right->nodes_.size() + 1);
            nodes_.append_range(right->nodes_);
            parameters_.append_range(right->parameters_);
            nullable_ |= right->nullable_;
        } else if constexpr (detail::temporal<decltype(rhs)>) {
            constexpr auto other = detail::scalar_domain<decltype(rhs)>();
            if (!temporal_combine(op, other)) return invalid();
            parameters_.emplace_back(std::in_place_type<decltype(rhs)>, rhs);
            nodes_.push_back({value_operation::parameter, other});
        } else {
            if (sql::ast::temporal_domain(domain())) return invalid();
            auto ok = std::visit([&]<class V>(V) {
                if constexpr (detail::compatible_operand<V, decltype(rhs)>) {
                    parameters_.emplace_back(std::in_place_type<V>, rhs);
                    return true;
                }
                return false;
            }, sample_);
            if (!ok) return invalid();
            nodes_.reserve_append(2);
            nodes_.push_back({value_operation::parameter, domain()});
        }
        nodes_.push_back({op, domain()});
        return std::move(*this);
    }
};

} // namespace refql

#endif // REFQL_DYNAMIC_ARITHMETIC_H
