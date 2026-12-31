#ifndef REFQL_SQL_AST_DETAIL_BUILDER_H
#define REFQL_SQL_AST_DETAIL_BUILDER_H

#include <refql/sql/ast/visitor.hpp>
#include <refql/sql/ast/diagnostic.hpp>

namespace refql::sql::ast::detail {

// Each pending entry owns one complete, contiguous subtree. Parents consume
// the most recent subtrees in reverse order, so sharing and cycles are impossible.
class builder
{
    struct subtree { id root; std::size_t height; };
    tree tree_;
    std::vector<subtree> pending_;
    parse_limits limits_;

public:
    constexpr builder(std::string_view input, parse_limits limits) : limits_(limits)
    {
        tree_.text_.assign(input);
    }

    // Reflected expressions synthesize the spelling as they emit nodes.
    constexpr std::string& text() noexcept { return tree_.text_; }

    [[nodiscard]] constexpr child_range append(std::span<const id> list)
    {
        auto& children = tree_.children_;
        child_range range{static_cast<std::uint32_t>(children.size()), static_cast<std::uint32_t>(list.size())};
        children.insert(children.end(), list.begin(), list.end());
        return range;
    }

    [[nodiscard]] constexpr refql::expected<id, parse_error_kind> push(node_value value, source_range source)
    {
        if (tree_.size() >= limits_.max_nodes || tree_.size() >= id{}.value)
            return refql::unexpected(parse_error_kind::node_limit_exceeded);

        std::size_t height = 1;
        reverse_children(tree_, value, [&](id child) {
            if (pending_.empty() || child != pending_.back().root)
                throw std::logic_error("refql: invalid AST construction order");
            height = std::max(height, pending_.back().height + 1);
            pending_.pop_back();
        });
        if (height > limits_.max_depth)
            return refql::unexpected(parse_error_kind::nesting_limit_exceeded);

        id index{static_cast<std::uint32_t>(tree_.size())};
        tree_.nodes_.push_back({std::move(value), source});
        pending_.push_back({index, height});
        return index;
    }

    [[nodiscard]] constexpr tree finish() &&
    {
        if (pending_.size() != 1 || pending_.back().root != tree_.root())
            throw std::logic_error("refql: incomplete AST");
        return std::move(tree_);
    }
};

} // namespace refql::sql::ast::detail

#endif // REFQL_SQL_AST_DETAIL_BUILDER_H
