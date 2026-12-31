#ifndef REFQL_SQL_AST_TREE_H
#define REFQL_SQL_AST_TREE_H

#include <refql/sql/ast/node.hpp>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace refql::sql::ast {

namespace detail {
class builder;
}

template<class Nodes, class Children, class Text>
class tree_storage;

/// Read-only borrow. Reacquire after moving, assigning or destroying the owner.
class tree_view
{
    std::span<const ast::node> nodes_;
    std::span<const id> children_;
    std::string_view text_;

    template<class, class, class> friend class tree_storage;
    constexpr tree_view(std::span<const ast::node> nodes, std::span<const id> children, std::string_view text)
        : nodes_(nodes), children_(children), text_(text) {}

public:
    constexpr tree_view() = default;
    [[nodiscard]] constexpr std::size_t size() const noexcept { return nodes_.size(); }
    [[nodiscard]] constexpr bool empty() const noexcept { return nodes_.empty(); }
    [[nodiscard]] constexpr id root() const noexcept
    {
        return empty() ? id{} : id{static_cast<std::uint32_t>(size() - 1)};
    }

    [[nodiscard]] constexpr const ast::node& node(id index) const
    {
        if (index.value >= size())
            throw std::out_of_range("refql: invalid AST node");
        return nodes_[index.value];
    }

    [[nodiscard]] constexpr std::span<const ast::node> nodes() const noexcept { return nodes_; }

    [[nodiscard]] constexpr std::span<const id> children(child_range range) const
    {
        if (range.offset > children_.size() || range.count > children_.size() - range.offset)
            throw std::out_of_range("refql: invalid AST child range");
        return children_.subspan(range.offset, range.count);
    }

    [[nodiscard]] constexpr std::string_view source() const noexcept { return text_; }
    [[nodiscard]] constexpr std::string_view source(source_range range) const
    {
        if (range.offset > text_.size() || range.length > text_.size() - range.offset)
            throw std::out_of_range("refql: invalid AST source range");
        return text_.substr(range.offset, range.length);
    }

    [[nodiscard]] constexpr std::string_view text(text_id index) const { return source(index.spelling); }
};

using tree = tree_storage<std::vector<node>, std::vector<id>, std::string>;

template<std::size_t N, std::size_t C, std::size_t L>
using static_tree = tree_storage<std::array<node, N>, std::array<id, C>, std::array<char, L>>;

template<class Nodes, class Children, class Text>
class tree_storage
{
    Nodes nodes_{};
    Children children_{};
    Text text_{};

    friend class detail::builder;
    template<auto Build> friend consteval auto make_static_tree();

    constexpr tree_storage() = default;

public:
    constexpr tree_storage() requires std::same_as<Nodes, std::vector<ast::node>> = default;

    explicit constexpr tree_storage(tree_view input) requires std::same_as<Nodes, std::vector<ast::node>>
        : nodes_(input.nodes_.begin(), input.nodes_.end()),
          children_(input.children_.begin(), input.children_.end()), text_(input.text_) {}

    [[nodiscard]] constexpr tree_view view() const & noexcept
    {
        return {nodes_, children_, {text_.data(), text_.size()}};
    }
    tree_view view() const && = delete;
    constexpr operator tree_view() const & noexcept { return view(); }
    operator tree_view() const && = delete;

    [[nodiscard]] constexpr std::size_t size() const noexcept { return nodes_.size(); }
    [[nodiscard]] constexpr bool empty() const noexcept { return nodes_.empty(); }
    [[nodiscard]] constexpr id root() const noexcept { return view().root(); }
    [[nodiscard]] constexpr const ast::node& node(id index) const { return view().node(index); }
    [[nodiscard]] constexpr auto nodes() const noexcept { return view().nodes(); }
    [[nodiscard]] constexpr auto children(child_range range) const { return view().children(range); }
    [[nodiscard]] constexpr auto source() const noexcept { return view().source(); }
    [[nodiscard]] constexpr auto source(source_range range) const { return view().source(range); }
    [[nodiscard]] constexpr auto text(text_id index) const { return view().text(index); }
};

/// Build must be a deterministic nullary callable returning a tree or a parse_result.
/// Compute the extents first, then copy into arrays without retaining any allocations.
template<auto Build>
consteval auto make_static_tree()
{
    auto build = []() constexpr -> tree {
        if constexpr (std::same_as<decltype(Build()), tree>)
            return Build();
        else {
            auto result = Build();
            if (!result)
                throw "refql: invalid static SQL expression";
            return std::move(*result);
        }
    };
    constexpr auto dimensions = [build] {
        auto t = build();
        return std::array{t.size(), t.children_.size(), t.text_.size()};
    }();
    static_tree<dimensions[0], dimensions[1], dimensions[2]> result;
    auto t = build();
    std::copy(t.nodes_.begin(), t.nodes_.end(), result.nodes_.begin());
    std::copy(t.children_.begin(), t.children_.end(), result.children_.begin());
    std::copy(t.text_.begin(), t.text_.end(), result.text_.begin());
    return result;
}

} // namespace refql::sql::ast

#endif // REFQL_SQL_AST_TREE_H
