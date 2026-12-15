#pragma once

#include <concepts>
#include <utility>
#include <vector>

#include <refql/query/description.hpp>

namespace refql::detail {

struct predicate_tag {};

template<class P>
concept predicate = std::derived_from<P, predicate_tag>;

struct no_operand {};

template<class Owner, std::size_t Index, expression_op Op, class V = no_operand>
struct comparison : predicate_tag
{
    using owner_type = Owner;
    [[no_unique_address]] V operand;

    static constexpr void describe(std::vector<expression_node>& nodes, std::size_t& slot)
    {
        if constexpr (std::same_as<V, no_operand>)
            nodes.push_back({Op, Index});
        else
            nodes.push_back({Op, Index, ++slot, 1});
    }

    template<class Visitor>
    void visit(this auto&& self, Visitor& visitor)
    {
        if constexpr (!std::same_as<V, no_operand>)
            visitor(std::integral_constant<std::size_t, Index>{},
                    std::forward_like<decltype(self)>(self.operand));
    }
};

template<expression_op Op, predicate L, predicate R>
struct binary_predicate : predicate_tag
{
    using owner_type = typename L::owner_type;
    L left;
    R right;

    static constexpr void describe(std::vector<expression_node>& nodes, std::size_t& slot)
    {
        L::describe(nodes, slot);
        R::describe(nodes, slot);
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
    P child;

    static constexpr void describe(std::vector<expression_node>& nodes, std::size_t& slot)
    {
        P::describe(nodes, slot);
        nodes.push_back({expression_op::logical_not});
    }

    template<class Visitor>
    void visit(this auto&& self, Visitor& visitor) { std::forward_like<decltype(self)>(self.child).visit(visitor); }
};

template<predicate L, predicate R>
    requires std::same_as<typename L::owner_type, typename R::owner_type>
auto operator&&(L left, R right)
{
    return binary_predicate<expression_op::logical_and, L, R>{{}, std::move(left), std::move(right)};
}

template<predicate L, predicate R>
    requires std::same_as<typename L::owner_type, typename R::owner_type>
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
