#ifndef REFQL_SQL_AST_VISITOR_H
#define REFQL_SQL_AST_VISITOR_H

#include <refql/sql/ast/tree.hpp>

#include <functional>
#include <type_traits>

namespace refql::sql::ast {

/// Dispatch on the concrete alternative of one node.
template<class Visitor>
constexpr decltype(auto) visit(tree_view tree, id index, Visitor&& visitor)
{
    return std::visit(std::forward<Visitor>(visitor), tree.node(index).value);
}

namespace detail {

// Reverse order lets both the builder and preorder visitor use a stack.
template<class Visitor>
constexpr void reverse_children(tree_view tree, const node_value& value, Visitor&& visitor)
{
    auto list = [&](child_range range) {
        auto children = tree.children(range);
        for (auto i = children.size(); i > 0; --i)
            visitor(children[i - 1]);
    };
    std::visit([&]<class T>(const T& item) {
        if constexpr (std::is_same_v<T, unary> || std::is_same_v<T, cast> || std::is_same_v<T, null_test>) {
            visitor(item.operand);
        } else if constexpr (std::is_same_v<T, binary>) {
            visitor(item.right);
            visitor(item.left);
        } else if constexpr (std::is_same_v<T, between>) {
            visitor(item.upper);
            visitor(item.lower);
            visitor(item.operand);
        } else if constexpr (std::is_same_v<T, in>) {
            list(item.values);
            visitor(item.operand);
        } else if constexpr (std::is_same_v<T, function>) {
            list(item.arguments);
        } else if constexpr (std::is_same_v<T, case_>) {
            if (item.fallback) visitor(*item.fallback);
            list(item.branches);
            if (item.operand) visitor(*item.operand);
        } else {
            static_assert(std::is_same_v<T, literal> || std::is_same_v<T, column> || std::is_same_v<T, special>);
        }
    }, value);
}

} // namespace detail

template<class Visitor>
constexpr void visit_preorder(tree_view tree, Visitor&& visitor)
{
    if (tree.empty())
        return;
    std::vector<id> pending{tree.root()};
    while (!pending.empty()) {
        auto index = pending.back();
        pending.pop_back();
        const auto& item = tree.node(index);
        std::invoke(visitor, index, item);
        detail::reverse_children(tree, item.value, [&](id child) { pending.push_back(child); });
    }
}

template<class Visitor>
constexpr void visit_postorder(tree_view tree, Visitor&& visitor)
{
    std::uint32_t index = 0;
    for (const auto& item : tree.nodes())
        std::invoke(visitor, id{index++}, item);
}

} // namespace refql::sql::ast

#endif // REFQL_SQL_AST_VISITOR_H
