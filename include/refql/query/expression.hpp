#ifndef REFQL_EXPRESSION_H
#define REFQL_EXPRESSION_H

#include <concepts>
#include <utility>
#include <vector>

#include <refql/query/scope.hpp>

namespace refql::detail {

template<class Scope>
concept grouped_scope = requires { Scope::grouping; };

template<class Scope>
concept static_grouped_scope = grouped_scope<Scope> && requires { Scope::is_key(column_ref{}); };

template<class Scope>
consteval bool allowed_column(column_ref column)
{
    // Only statically selected keys can be checked here. Runtime groups
    // check the resolved columns before backend dispatch.
    if constexpr (static_grouped_scope<Scope>)
        return Scope::is_key(column);
    return true;
}

struct predicate_tag {};

template<class P>
concept predicate = std::derived_from<P, predicate_tag>;

// Source membership is a property of every leaf, including under OR and NOT.
template<class P, class Scope>
concept predicate_for = predicate<P> && P::template accepts<Scope>();

struct no_operand {};

template<class Owner, class Role, std::size_t Index, expression_op Op, class V = no_operand>
struct comparison : predicate_tag
{
    using owner_type = Owner;
    using role_type = Role;
    static constexpr auto index = Index;
    [[no_unique_address]] V operand;

    template<class Scope>
    static consteval bool accepts()
    {
        if constexpr (!Scope::template accepts<Owner, Role>())
            return false;
        else if constexpr (!allowed_column<Scope>({Scope::template source_index<Owner, Role>(), Index}))
            return false;
        else if constexpr (Op == expression_op::is_null || Op == expression_op::is_not_null)
            return entity_descriptor<Owner>::columns[Index].nullable
                || Scope::nullability[Scope::template source_index<Owner, Role>()];
        else
            return true;
    }

    template<class Scope>
    static constexpr void describe(std::vector<expression_node>& nodes, std::size_t& slot)
    {
        constexpr column_ref column{Scope::template source_index<Owner, Role>(), Index};
        if constexpr (std::same_as<V, no_operand>)
            nodes.push_back({Op, column});
        else
            nodes.push_back({Op, column, ++slot, 1});
    }

    template<class Visitor>
    void visit(this auto&& self, Visitor& visitor)
    {
        if constexpr (!std::same_as<V, no_operand>)
            visitor(std::type_identity<comparison>{},
                    std::forward_like<decltype(self)>(self.operand));
    }
};

template<class Left, class Right, expression_op Op>
struct column_comparison : predicate_tag
{
    using owner_type = std::conditional_t<same_source<Left, Right>, typename Left::owner_type, void>;
    using role_type = combined_role<Left, Right>;
    using left = Left;
    using right = Right;
    static constexpr auto operation = Op;

    template<class Scope>
    static consteval bool accepts()
    {
        if constexpr (in_scope<Left, Scope> && in_scope<Right, Scope>)
            return allowed_column<Scope>(Scope::template resolve<Left::member, typename Left::role_type>())
                && allowed_column<Scope>(Scope::template resolve<Right::member, typename Right::role_type>());
        return false;
    }

    template<class Scope>
    static constexpr void describe(std::vector<expression_node>& nodes, std::size_t&)
    {
        expression_node node{Op, Scope::template resolve<Left::member, typename Left::role_type>()};
        node.other = Scope::template resolve<Right::member, typename Right::role_type>();
        nodes.push_back(node);
    }

    void visit(auto&) const {}
};

template<expression_op Op, predicate L, predicate R>
struct binary_predicate : predicate_tag
{
    using owner_type = std::conditional_t<same_source<L, R>, typename L::owner_type, void>;
    using role_type = combined_role<L, R>;
    L left;
    R right;

    template<class Scope>
    static consteval bool accepts() { return predicate_for<L, Scope> && predicate_for<R, Scope>; }

    template<class Scope>
    static constexpr void describe(std::vector<expression_node>& nodes, std::size_t& slot)
    {
        L::template describe<Scope>(nodes, slot);
        R::template describe<Scope>(nodes, slot);
        nodes.push_back({Op});
    }

    template<class Visitor>
    void visit(this auto&& self, Visitor& visitor)
    {
        std::forward_like<decltype(self)>(self.left).visit(visitor);
        std::forward_like<decltype(self)>(self.right).visit(visitor);
    }
};

template<predicate P>
struct negation : predicate_tag
{
    using owner_type = typename P::owner_type;
    using role_type = typename P::role_type;
    P child;

    template<class Scope>
    static consteval bool accepts() { return predicate_for<P, Scope>; }

    template<class Scope>
    static constexpr void describe(std::vector<expression_node>& nodes, std::size_t& slot)
    {
        P::template describe<Scope>(nodes, slot);
        nodes.push_back({expression_op::logical_not});
    }

    template<class Visitor>
    void visit(this auto&& self, Visitor& visitor) { std::forward_like<decltype(self)>(self.child).visit(visitor); }
};

template<predicate L, predicate R>
auto operator&&(L left, R right)
{
    return binary_predicate<expression_op::logical_and, L, R>{{}, std::move(left), std::move(right)};
}

template<predicate L, predicate R>
auto operator||(L left, R right)
{
    return binary_predicate<expression_op::logical_or, L, R>{{}, std::move(left), std::move(right)};
}

template<predicate P>
auto operator!(P child)
{
    return negation<P>{{}, std::move(child)};
}

} // namespace refql::detail

#endif // REFQL_EXPRESSION_H
