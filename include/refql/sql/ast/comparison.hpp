#ifndef REFQL_SQL_AST_COMPARISON_H
#define REFQL_SQL_AST_COMPARISON_H

#include <refql/sql/ast/resolution.hpp>
#include <refql/sql/ast/visitor.hpp>

namespace refql::sql::ast {

enum class comparison_mode { structural, normalized, compatible };
enum class comparison_status { equivalent, different, indeterminate };
enum class difference_kind
{
    node_kind_mismatch, operator_mismatch, column_mismatch, literal_kind_mismatch,
    literal_value_mismatch, function_mismatch, argument_count_mismatch,
    cast_mismatch, type_mismatch, unsupported_equivalence
};

struct comparison_options
{
    comparison_mode mode = comparison_mode::normalized;
    ast::context context = context::standalone;
};

struct difference
{
    difference_kind kind;
    std::vector<std::uint32_t> path;
    std::string expected, actual;
    std::optional<source_range> expected_source, actual_source;
};

struct comparison_report
{
    comparison_status status = comparison_status::equivalent;
    std::vector<difference> differences;

    [[nodiscard]] bool equivalent() const noexcept { return status == comparison_status::equivalent; }
    [[nodiscard]] bool different() const noexcept { return status == comparison_status::different; }
    [[nodiscard]] bool indeterminate() const noexcept { return status == comparison_status::indeterminate; }
};

namespace detail {

struct cursor
{
    tree_view tree;
    const resolved_tree* resolved = nullptr;

    constexpr std::string_view spelling(id index, text_id text) const
    {
        return resolved ? resolved->symbol(index) : tree.text(text);
    }
};

// Children are compared separately. Postorder and each node's arity
// uniquely determine the edges in a builder-produced tree.
constexpr std::optional<difference_kind> local_difference(cursor a, id i, cursor b, id j)
{
    using enum difference_kind;
    const auto& left = a.tree.node(i).value;
    const auto& right = b.tree.node(j).value;
    if (left.index() != right.index()) return node_kind_mismatch;
    return std::visit([&]<class T>(const T& x) -> std::optional<difference_kind> {
        const auto& y = std::get<T>(right);
        auto same = [&](text_id l, text_id r) { return a.spelling(i, l) == b.spelling(j, r); };
        if constexpr (std::same_as<T, column>) {
            if (!same(x.name, y.name)) return column_mismatch;
        } else if constexpr (std::same_as<T, literal>) {
            if (x.kind != y.kind) return literal_kind_mismatch;
            if (!same(x.value, y.value)) return literal_value_mismatch;
        } else if constexpr (std::same_as<T, unary> || std::same_as<T, binary>) {
            if (x.operation != y.operation) return operator_mismatch;
        } else if constexpr (std::same_as<T, special>) {
            if (x.kind != y.kind) return literal_value_mismatch;
        } else if constexpr (std::same_as<T, function>) {
            if (!same(x.name, y.name)) return function_mismatch;
            if (x.arguments.count != y.arguments.count) return argument_count_mismatch;
        } else if constexpr (std::same_as<T, cast>) {
            if (!same(x.type, y.type)) return cast_mismatch;
        } else if constexpr (std::same_as<T, case_>) {
            if (x.operand.has_value() != y.operand.has_value() || x.fallback.has_value() != y.fallback.has_value()
                || x.branches.count != y.branches.count) return argument_count_mismatch;
        } else {
            if (x.negated != y.negated) return operator_mismatch;
            if constexpr (std::same_as<T, in>)
                if (x.values.count != y.values.count) return argument_count_mismatch;
        }
        if (a.resolved && a.resolved->type(i) != b.resolved->type(j)) return type_mismatch;
        return {};
    }, left);
}

inline comparison_report compare_nodes(cursor a, cursor b, bool skip_identity)
{
    comparison_report report;
    if (a.tree.empty() || b.tree.empty()) {
        if (a.tree.empty() != b.tree.empty()) {
            report.status = comparison_status::different;
            report.differences.push_back({difference_kind::node_kind_mismatch, {},
                std::string(a.tree.source()), std::string(b.tree.source()), {}, {}});
        }
        return report;
    }
    auto descend = [&](cursor side, id index) {
        if (skip_identity && side.resolved->identity_cast(index))
            return std::get<cast>(side.tree.node(index).value).operand;
        return index;
    };
    struct frame { id left, right; std::uint32_t position, depth; };
    std::vector<frame> stack{{a.tree.root(), b.tree.root(), 0, 0}};
    std::vector<std::uint32_t> path;
    std::vector<id> children;
    while (!stack.empty()) {
        auto [i, j, position, depth] = stack.back();
        stack.pop_back();
        path.resize(depth);
        if (depth) path.back() = position;
        i = descend(a, i);
        j = descend(b, j);
        const auto& left = a.tree.node(i);
        const auto& right = b.tree.node(j);
        if (auto why = local_difference(a, i, b, j)) {
            report.status = comparison_status::different;
            report.differences.push_back({*why, path, std::string(a.tree.source(left.source)),
                                          std::string(b.tree.source(right.source)), left.source, right.source});
            continue;
        }
        children.clear();
        reverse_children(a.tree, left.value, [&](id child) { children.push_back(child); });
        std::size_t next = 0;
        reverse_children(b.tree, right.value, [&](id child) {
            auto pos = static_cast<std::uint32_t>(children.size() - next - 1);
            stack.push_back({children[next++], child, pos, depth + 1});
        });
    }
    return report;
}

} // namespace detail

[[nodiscard]] constexpr bool operator==(tree_view a, tree_view b)
{
    if (a.size() != b.size()) return false;
    for (std::uint32_t i = 0; i < a.size(); ++i)
        if (detail::local_difference({a}, id{i}, {b}, id{i})) return false;
    return true;
}

[[nodiscard]] inline comparison_report compare(tree_view expected, tree_view actual)
{
    return detail::compare_nodes({expected}, {actual}, false);
}

[[nodiscard]] inline comparison_report compare(const resolved_tree& expected, const resolved_tree& actual,
                                               comparison_options options = {})
{
    if (options.mode == comparison_mode::structural)
        return compare(expected.tree(), actual.tree());
    if (!expected.complete() || !actual.complete() || expected.backend() != actual.backend())
        return {comparison_status::indeterminate, {{difference_kind::unsupported_equivalence, {},
            std::string(expected.tree().source()), std::string(actual.tree().source()), {}, {}}}};

    auto index = [](context c) { return c == context::index_expression || c == context::index_predicate; };
    bool compatible = options.mode == comparison_mode::compatible && !index(options.context)
        && !index(expected.context()) && !index(actual.context());
    return detail::compare_nodes({expected.tree(), &expected}, {actual.tree(), &actual}, compatible);
}

[[nodiscard]] inline bool equivalent(const resolved_tree& expected, const resolved_tree& actual,
                                     comparison_options options = {})
{
    return compare(expected, actual, options).equivalent();
}

} // namespace refql::sql::ast

#endif // REFQL_SQL_AST_COMPARISON_H
