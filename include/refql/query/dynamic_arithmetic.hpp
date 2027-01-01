#ifndef REFQL_DYNAMIC_ARITHMETIC_H
#define REFQL_DYNAMIC_ARITHMETIC_H

#include <variant>
#include <refql/query/scalar.hpp>

namespace refql {

template<class Scope> class dynamic_number;

namespace detail {

// Currency tags never enter a backend. Preserve their identity while a
// runtime field is erased, then use an ordinary int64 binding for the value.
template<class T> inline constexpr char currency_identity{};
struct decimal_sample
{
    unsigned scale;
    const char* currency;
    constexpr bool operator==(const decimal_sample&) const = default;
};

template<decimal_value T>
constexpr decimal_sample sample_of()
{
    return {T::scale, monetary<T> ? &currency_identity<typename T::currency> : nullptr};
}

using numeric_parameter = std::variant<signed char, unsigned char, short, unsigned short, int, unsigned,
                                       long, unsigned long, long long, unsigned long long, float, double,
                                       std::chrono::sys_days, std::chrono::sys_seconds, time_of_day,
                                       std::chrono::sys_time<std::chrono::milliseconds>,
                                       std::chrono::sys_time<std::chrono::microseconds>,
                                       std::chrono::days, std::chrono::hours, std::chrono::minutes,
                                       std::chrono::seconds, std::chrono::milliseconds, std::chrono::microseconds>;

template<class F>
concept arithmetic_field = numeric_field<F> || (typed_field<F> && (temporal<typename F::value_type> || decimal_value<typename F::value_type>));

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
        if (sql::ast::temporal_domain(expr->domain()) || sql::ast::decimal_domain(expr->domain()))
            return refql::unexpected(error{-1, -1, "use an explicit domain conversion", "expression"});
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
    [[nodiscard]] auto multiply(this auto self, auto rhs, unsigned scale, rounding mode = rounding::exact)
        -> result<dynamic_number<Scope>>
    {
        auto expr = std::move(self).numeric();
        if (!expr) return refql::unexpected(std::move(expr.error()));
        return std::move(*expr).decimal(value_operation::multiply, std::move(rhs), scale, mode);
    }
    [[nodiscard]] auto divide(this auto self, auto rhs, unsigned scale, rounding mode = rounding::exact)
        -> result<dynamic_number<Scope>>
    {
        auto expr = std::move(self).numeric();
        if (!expr) return refql::unexpected(std::move(expr.error()));
        return std::move(*expr).decimal(value_operation::divide, std::move(rhs), scale, mode);
    }
    [[nodiscard]] auto rescale(this auto self, unsigned scale, rounding mode = rounding::exact)
        -> result<dynamic_number<Scope>>
    {
        auto expr = std::move(self).numeric();
        if (!expr) return refql::unexpected(std::move(expr.error()));
        if (!expr->fixed_ || scale > 18 || mode > rounding::half_even) return expr->invalid();
        expr->fixed_->scale = scale;
        expr->nodes_.push_back({value_operation::decimal_rescale, expr->domain()});
        expr->nodes_.back().mode = mode;
        return expr;
    }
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
    std::optional<detail::decimal_sample> fixed_;
    bool nullable_;

    bool combine_fixed(value_operation& op, std::optional<detail::decimal_sample> right,
                       aggregate_input rhs, std::optional<unsigned> target)
    {
        using enum value_operation;
        auto integral = [](aggregate_input d) {
            using enum aggregate_input;
            return d == i8 || d == i16 || d == i32 || d == i64;
        };
        auto a = fixed_.value_or(detail::decimal_sample{});
        auto b = right.value_or(detail::decimal_sample{});
        if ((!fixed_ && !integral(domain())) || (!right && !integral(rhs))) return false;
        if (op == add || op == subtract) {
            if (!fixed_ || !right || a.currency != b.currency) return false;
            op = op == add ? decimal_add : decimal_subtract;
            a.scale = std::max(a.scale, b.scale);
        } else if (op == multiply) {
            if (a.currency && b.currency) return false;
            op = decimal_multiply;
            if (b.currency) a.currency = b.currency;
            a.scale = target.value_or(a.scale + b.scale);
        } else if (op == divide && target && fixed_) {
            if (b.currency && a.currency != b.currency) return false;
            op = decimal_divide;
            if (b.currency) a.currency = nullptr;
            a.scale = *target;
        } else return false;
        fixed_ = a;
        return a.scale <= 18;
    }

    result<dynamic_number> decimal(value_operation op, auto rhs, std::optional<unsigned> scale, rounding mode) &&
    {
        if (mode > rounding::half_even) return invalid();
        if constexpr (requires { { std::move(rhs).numeric() } -> std::same_as<result<dynamic_number>>; }) {
            auto right = std::move(rhs).numeric();
            if (!right) return refql::unexpected(std::move(right.error()));
            if ((!fixed_ && !right->fixed_) || !combine_fixed(op, right->fixed_, right->domain(), scale)) return invalid();
            nodes_.reserve_append(right->nodes_.size() + 1);
            nodes_.append_range(right->nodes_);
            parameters_.append_range(right->parameters_);
            nullable_ |= right->nullable_;
        } else if constexpr (detail::decimal_factor<decltype(rhs)>) {
            constexpr auto other = detail::scalar_domain<decltype(rhs)>();
            std::optional<detail::decimal_sample> sample;
            if constexpr (detail::decimal_value<decltype(rhs)>) sample = detail::sample_of<decltype(rhs)>();
            if ((!fixed_ && !sample) || !combine_fixed(op, sample, other, scale)) return invalid();
            parameters_.emplace_back(detail::coefficient(rhs));
            nodes_.push_back({value_operation::parameter, other});
        } else return invalid();
        nodes_.push_back({op, domain()});
        nodes_.back().mode = mode;
        return std::move(*this);
    }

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
          nullable_(detail::is_optional<detail::projected_type<Scope, F>>)
    {
        using V = typename F::value_type;
        if constexpr (detail::decimal_value<V>) {
            fixed_ = detail::sample_of<V>();
            sample_.template emplace<std::int64_t>();
        } else sample_.template emplace<V>();
    }

    [[nodiscard]] bool nullable() const noexcept { return nullable_; }
    [[nodiscard]] aggregate_input domain() const
    {
        if (fixed_) return sql::ast::decimal_domain(fixed_->scale);
        return std::visit([](auto v) { return detail::scalar_domain<decltype(v)>(); }, sample_);
    }

    [[nodiscard]] result<dynamic_number> numeric() && { return std::move(*this); }

    template<class T> requires (detail::decimal_value<detail::number_type<T>> || detail::numeric_type<detail::number_type<T>> || detail::temporal<detail::number_type<T>>)
    [[nodiscard]] auto as(this auto self) -> result<detail::resolved_scalar<Scope, T>>
    {
        using V = detail::number_type<T>;
        if (self.nullable_ != detail::is_optional<T>) return invalid();
        if constexpr (detail::decimal_value<V>) {
            if (self.fixed_ != detail::sample_of<V>()) return invalid();
        } else if (self.fixed_ || !std::holds_alternative<V>(self.sample_)) return invalid();
        return detail::resolved_scalar<Scope, T>(std::move(self.nodes_), std::move(self.parameters_));
    }

    [[nodiscard]] result<dynamic_number> combine(value_operation op, auto rhs) &&
    {
        if (fixed_ || detail::decimal_value<decltype(rhs)>)
            return std::move(*this).decimal(op, std::move(rhs), std::nullopt, rounding::exact);
        if (op < value_operation::add || op > value_operation::modulo
            || (op == value_operation::modulo && domain() >= aggregate_input::real32))
            return invalid();
        if constexpr (requires { { std::move(rhs).numeric() } -> std::same_as<result<dynamic_number>>; }) {
            auto right = std::move(rhs).numeric();
            if (!right) return refql::unexpected(std::move(right.error()));
            if (right->fixed_) {
                if (!combine_fixed(op, right->fixed_, right->domain(), std::nullopt)) return invalid();
            } else if (sql::ast::temporal_domain(domain()) || sql::ast::temporal_domain(right->domain())) {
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
