#ifndef REFQL_DYNAMIC_PREDICATE_H
#define REFQL_DYNAMIC_PREDICATE_H

#include <array>
#include <ranges>
#include <vector>

#include <refql/query/expression.hpp>
#include <refql/query/operand.hpp>
#include <refql/query/relationship_operand.hpp>

namespace refql {

namespace detail {

template<class> struct condition_value;

template<class Query>
auto dynamic_continuation(const Query& query, const typename Query::entity_type& last);

// The outer variant identifies a source. The inner variant retains the
// existing field index and owns the unwrapped operand.
template<class... Sources>
auto scoped_operands(query_scope<Sources...>*)
    -> std::variant<operand_t<typename Sources::entity_type>...>;

} // namespace detail

template<reflected_record T, class Role = detail::unqualified, class Scope = detail::single_scope<T, Role>>
class dynamic_predicate
{
    using operand = std::conditional_t<Scope::size == 1, detail::operand_t<T>,
                                       decltype(detail::scoped_operands(static_cast<Scope*>(nullptr)))>;
    predicate_tree nodes_;
    std::vector<operand> operands_;
    detail::relationship_bindings related_;

    // A projected CASE owns the predicate tree elsewhere. Keep a slot map
    // only when the writer must interleave local and related operands.
    struct condition_operands
    {
        std::vector<operand> local;
        std::vector<detail::relationship_parameter> nested;
        std::vector<std::size_t> nested_slots;

        void visit_bound(auto& visitor) const
        {
            auto bind = [&](const auto& value) { visitor(std::type_identity<void>{}, value); };
            std::size_t i = 0, j = 0;
            while (i < local.size()) {
                if (j < nested_slots.size() && nested_slots[j] == i + j + 1) {
                    bind(nested[j++]);
                    continue;
                }
                if constexpr (Scope::size == 1)
                    std::visit(bind, local[i++]);
                else
                    std::visit([&](const auto& field) { std::visit(bind, field); }, local[i++]);
            }
            while (j < nested.size()) bind(nested[j++]);
        }
    };

    template<class> friend struct detail::condition_value;

    auto take_condition_operands() &&
    {
        condition_operands values{std::move(operands_), std::move(related_.values), {}};
        if (!values.local.empty() && !values.nested.empty()) {
            values.nested_slots.reserve(values.nested.size());
            for (const auto& node : nodes_)
                if (node.operation == expression_op::relationship)
                    for (std::size_t i = 0; i < node.operand_count; ++i)
                        values.nested_slots.push_back(node.operand_index + i);
        }
        return values;
    }

    template<class Query>
    friend auto detail::dynamic_continuation(const Query&, const typename Query::entity_type&);

    dynamic_predicate() = default;

    template<reflected_record, class, class> friend class dynamic_select_query;
    template<class, class, class> friend class grouped_query;
    template<reflected_record, class, class> friend class dynamic_predicate;

    void append(dynamic_predicate&& right, expression_op op)
    {
        nodes_.reserve_append(right.nodes_.size() + 1);
        for (auto& node : right.nodes_) {
            if (node.operand_index)
                node.operand_index += operands_.size() + related_.values.size();
            if (node.operation == expression_op::relationship)
                node.column.field_index += related_.shapes.size();
        }
        if (!right.related_.shapes.empty()) {
            related_.shapes.append_range(std::move(right.related_.shapes) | std::views::as_rvalue);
            related_.values.append_range(std::move(right.related_.values) | std::views::as_rvalue);
        }
        operands_.append_range(std::move(right.operands_) | std::views::as_rvalue);
        nodes_.combine(right.nodes_, {op});
    }

public:
    using owner_type = T;
    using role_type = Role;
    using scope_type = Scope;

    static dynamic_predicate related(detail::bound_relationship relation)
    {
        dynamic_predicate out;
        auto count = relation.values.size();
        out.nodes_.push_back({expression_op::relationship, {}, count ? 1u : 0u, count});
        out.related_.append(std::move(relation));
        return out;
    }

    void describe_condition(relationship_condition& condition) const
    {
        condition.predicate = nodes_;
        condition.nested = related_.shapes;
    }

    template<class P> requires requires {
        typename P::scalar_expression;
        requires std::same_as<typename P::value_type, bool>;
        requires P::template accepts<Scope>();
    }
    dynamic_predicate(const P& predicate)
        : dynamic_predicate(related(detail::bind_scalar<Scope>(predicate))) {}

    // A runtime predicate already owns the field variants. The visitor
    // used for binding needs only the value, in stored operand order.
    template<class Visitor>
    void visit(Visitor& visitor) const
    {
        auto operand = [&](const auto& value) { visitor(std::type_identity<void>{}, value); };
        for (const auto& value : operands_) {
            if constexpr (Scope::size == 1)
                std::visit(operand, value);
            else
                std::visit([&](const auto& field) { std::visit(operand, field); }, value);
        }
    }

    // Interleave the nested parameters with the ordinary field operands
    // in postfix leaf order. The ordinary path needs no node traversal.
    void visit_bound(auto& visitor) const
    {
        if (related_.values.empty())
            return visit(visitor);
        auto local = operands_.begin();
        auto nested = related_.values.begin();
        auto bind = [&](const auto& value) { visitor(std::type_identity<void>{}, value); };
        for (const auto& node : nodes_) {
            for (std::size_t n = 0; n < node.operand_count; ++n) {
                if (node.operation == expression_op::relationship)
                    bind(*nested++);
                else if constexpr (Scope::size == 1)
                    std::visit(bind, *local++);
                else
                    std::visit([&](const auto& field) { std::visit(bind, field); }, *local++);
            }
        }
    }

    // A single-source IN list or predicate can be lifted only when its
    // owner resolves uniquely. A joined predicate already has its scope.
    template<reflected_record U, class Other>
        requires (Scope::template accepts<U, Other>())
    dynamic_predicate(dynamic_predicate<U, Other> predicate)
        : nodes_(std::move(predicate.nodes_)), related_(std::move(predicate.related_))
    {
        if constexpr (Scope::size == 1) {
            operands_ = std::move(predicate.operands_);
        } else {
            constexpr auto source = Scope::template source_index<U, Other>();
            auto rebase = [&](this auto&& self, auto& test) -> void {
                for (auto& node : test.scalar)
                    if (node.operation == value_operation::field)
                        node.column.source_index = source;
                    else if (node.operation == value_operation::schema_value)
                        node.arguments = source;
                for (auto& condition : test.nested) {
                    if (condition.test == relationship_test::count) {
                        condition.outer_source = source;
                        continue;
                    }
                    for (auto& node : condition.predicate) {
                        node.column.source_index = source;
                        if (node.compares_fields()) node.other.source_index = source;
                    }
                    for (auto& inner : condition.nested)
                        if (inner.test == relationship_test::scalar) self(inner);
                }
            };
            for (auto& test : related_.shapes)
                if (test.test == relationship_test::scalar) rebase(test);
            for (auto& node : nodes_)
                if (node.operation != expression_op::logical_and && node.operation != expression_op::logical_or
                    && node.operation != expression_op::logical_not)
                {
                    node.column.source_index = source;
                    if (node.compares_fields())
                        node.other.source_index = source;
                }
            operands_.reserve(predicate.operands_.size());
            for (auto& value : predicate.operands_)
                operands_.emplace_back(std::in_place_index<source>, std::move(value));
        }
    }

    // Implicit conversion lets static predicates participate in mixed Boolean
    // expressions. The owner and operand types are checked before conversion.
    template<detail::predicate P>
        requires detail::predicate_for<P, Scope>
    dynamic_predicate(P predicate)
    {
        std::size_t slot = 0;
        P::template describe<Scope>(nodes_, slot);
        operands_.reserve(slot);
        auto store = [&]<class Leaf>(std::type_identity<Leaf>, auto&& value) {
            constexpr auto field = std::in_place_index<Leaf::index>;
            if constexpr (Scope::size == 1) {
                operands_.emplace_back(field, std::forward<decltype(value)>(value));
            } else {
                constexpr auto source = Scope::template source_index<typename Leaf::owner_type,
                                                                      typename Leaf::role_type>();
                operands_.emplace_back(std::in_place_index<source>, field, std::forward<decltype(value)>(value));
            }
        };
        std::move(predicate).visit(store);
    }

    template<std::size_t Index, class R>
        requires (Scope::size == 1) && detail::operand_range<R, std::variant_alternative_t<Index, detail::operand_t<T>>>
    static dynamic_predicate membership(R&& values)
    {
        using value_type = std::variant_alternative_t<Index, detail::operand_t<T>>;
        dynamic_predicate result;
        if constexpr (std::ranges::sized_range<R>)
            result.operands_.reserve(std::ranges::size(values));
        auto store = [&](auto&& range) {
            for (auto&& value : range)
                result.operands_.emplace_back(std::in_place_index<Index>,
                    detail::own_operand<value_type>(std::forward<decltype(value)>(value)));
        };
        if constexpr (detail::consume_elements<R>)
            store(values | std::views::as_rvalue);
        else
            store(values);
        const auto count = result.operands_.size();
        result.nodes_.push_back({expression_op::in, {0, Index}, count ? 1u : 0u, count});
        return result;
    }

    friend dynamic_predicate operator&&(dynamic_predicate left, dynamic_predicate right)
    {
        left.append(std::move(right), expression_op::logical_and);
        return left;
    }

    friend dynamic_predicate operator||(dynamic_predicate left, dynamic_predicate right)
    {
        left.append(std::move(right), expression_op::logical_or);
        return left;
    }

    friend dynamic_predicate operator!(dynamic_predicate predicate)
    {
        predicate.nodes_.push_back({expression_op::logical_not});
        return predicate;
    }
};

namespace detail {

template<class P>
concept single_source_predicate =
    std::same_as<P, dynamic_predicate<typename P::owner_type, typename P::role_type>>;

template<class L, class R>
concept mixed_predicates = same_source<L, R>
    && ((predicate<L> && single_source_predicate<R>) || (single_source_predicate<L> && predicate<R>));

} // namespace detail

// When a runtime selection meets a qualified static predicate, carry the
// explicit role into both operands before combining their postfix sequences.
template<class L, class R> requires detail::mixed_predicates<L, R>
auto operator&&(L left, R right)
{
    using result_type = dynamic_predicate<typename L::owner_type, detail::combined_role<L, R>>;
    return result_type(std::move(left)) && result_type(std::move(right));
}

template<class L, class R> requires detail::mixed_predicates<L, R>
auto operator||(L left, R right)
{
    using result_type = dynamic_predicate<typename L::owner_type, detail::combined_role<L, R>>;
    return result_type(std::move(left)) || result_type(std::move(right));
}

} // namespace refql

#endif // REFQL_DYNAMIC_PREDICATE_H
