#ifndef REFQL_SQL_AST_BRANCHES_H
#define REFQL_SQL_AST_BRANCHES_H

#include <refql/sql/ast/node.hpp>
#include <algorithm>
#include <bit>
#include <concepts>
#include <memory_resource>
#include <span>
#include <stdexcept>
#include <vector>

namespace refql::sql::ast {

// Nodes are contiguous in postorder. Children precede their parent and
// siblings follow one another. Relative distances survive concatenation,
// vector growth, static promotion and copying to a different resource.
struct edges
{
    std::uint32_t width = 1; // Complete subtree, including this node.
    std::uint32_t first = 0; // Backwards to first child.
    std::uint32_t parent = 0;
    std::uint32_t next = 0;
    constexpr bool operator==(const edges&) const = default;
};

constexpr std::uint32_t index_of(std::size_t n)
{
    if (n >= id{}.value) throw std::length_error("SQL AST index out of range");
    return static_cast<std::uint32_t>(n);
}

namespace detail {

// A null resource uses the ordinary allocator, including during constant
// evaluation. A supplied resource is borrowed, never implicitly installed
// as the process default. Copies keep the source's allocation policy.
template<class T>
struct node_allocator
{
    using value_type = T;
    using propagate_on_container_move_assignment = std::true_type;
    using propagate_on_container_copy_assignment = std::true_type;
    using propagate_on_container_swap = std::true_type;
    std::pmr::memory_resource* resource{};
    constexpr node_allocator() noexcept = default;
    constexpr explicit node_allocator(std::pmr::memory_resource* r) noexcept : resource(r) {}
    template<class U> constexpr node_allocator(const node_allocator<U>& other) noexcept : resource(other.resource) {}
    constexpr bool operator==(const node_allocator&) const = default;
    constexpr T* allocate(std::size_t n)
    {
        if (resource) return std::pmr::polymorphic_allocator<T>{resource}.allocate(n);
        return std::allocator<T>{}.allocate(n);
    }
    constexpr void deallocate(T* p, std::size_t n) noexcept
    {
        if (resource) std::pmr::polymorphic_allocator<T>{resource}.deallocate(p, n);
        else std::allocator<T>{}.deallocate(p, n);
    }
};

} // namespace detail

struct predicate_node;

template<class Node>
class branches
{
    using storage = std::vector<Node, detail::node_allocator<Node>>;
    storage data_;

    constexpr void attach(std::size_t i)
    {
        auto& root = data_[i];
        root.links = {};
        if constexpr (requires { root.native_test; }) root.native_test = false;
        if constexpr (requires { root.odd; }) root.odd = false;
        auto start = i;
        std::size_t next = 0;
        for (auto n = root.arity(); n; --n) {
            if (!start || !data_[start - 1].links.width || data_[start - 1].links.width > start) {
                // Incomplete low-level input is diagnosed by the validator.
                root.links.width = 0;
                return;
            }
            const auto pos = start - 1;
            auto& child = data_[pos];
            if constexpr (requires { root.attach_child(child); }) root.attach_child(child);
            child.links.parent = static_cast<std::uint32_t>(i - pos);
            child.links.next = next ? static_cast<std::uint32_t>(next - pos) : 0;
            if constexpr (requires { child.odd; }) child.odd = (n - 1) % 2;
            next = pos;
            start -= child.links.width;
        }
        root.links.width = static_cast<std::uint32_t>(i - start + 1);
        if (start != i) root.links.first = static_cast<std::uint32_t>(i - next);
    }

public:
    using value_type = Node;
    constexpr branches() = default;
    constexpr explicit branches(std::pmr::memory_resource& r) : data_(detail::node_allocator<Node>(&r)) {}
    constexpr explicit branches(std::span<const Node> input) { assign_range(input); }
    constexpr branches(std::initializer_list<Node> input)
    {
        reserve(input.size());
        for (auto node : input) push_back(node);
    }

    constexpr auto resource() const noexcept { return data_.get_allocator().resource; }
    constexpr auto begin() noexcept { return data_.begin(); }
    constexpr auto begin() const noexcept { return data_.begin(); }
    constexpr auto end() noexcept { return data_.end(); }
    constexpr auto end() const noexcept { return data_.end(); }
    constexpr auto size() const noexcept { return data_.size(); }
    constexpr auto capacity() const noexcept { return data_.capacity(); }
    constexpr bool empty() const noexcept { return data_.empty(); }
    constexpr auto& operator[](std::size_t i) noexcept { return data_[i]; }
    constexpr const auto& operator[](std::size_t i) const noexcept { return data_[i]; }
    constexpr auto& front() noexcept { return data_.front(); }
    constexpr const auto& front() const noexcept { return data_.front(); }
    constexpr auto& back() noexcept { return data_.back(); }
    constexpr const auto& back() const noexcept { return data_.back(); }
    constexpr bool operator==(const branches&) const = default;
    constexpr void reserve(std::size_t n) { data_.reserve(index_of(n)); }
    // Append a subtree and its parent without two successive reallocations.
    // Round up the required size, including for a long left-associated chain.
    constexpr void reserve_append(std::size_t extra)
    {
        constexpr std::size_t limit = id{}.value - 1;
        if (extra > limit - size()) throw std::length_error("SQL AST index out of range");
        auto required = size() + extra;
        if (required <= capacity()) return;
        reserve(required > limit / 2 ? required : std::bit_ceil(required));
    }
    constexpr void push_back(Node node)
    {
        index_of(size() + 1);
        data_.push_back(node);
        attach(size() - 1);
    }
    // Append already linked, independent subtrees without walking them.
    constexpr void append_range(std::span<const Node> nodes)
    {
        index_of(size() + nodes.size());
        data_.insert(end(), nodes.begin(), nodes.end());
    }

    // Two complete predicates already give us both child positions. Only
    // the two roots acquire new edges. Scalar nodes have distinct parity
    // rules and continue to use attach().
    constexpr void combine(const branches& other, Node root) requires std::same_as<Node, predicate_node>
    {
        const auto lhs = size();
        if (this == &other) return combine(branches(other), root);
        const std::span<const Node> rhs(other);
        const auto total = index_of(lhs + rhs.size() + 1);
        if (capacity() < total) reserve_append(rhs.size() + 1);
        // Preserve the usual diagnostics for incomplete low-level input.
        if (empty() || rhs.empty() || root.arity() != 2
            || back().links.width != lhs || rhs.back().links.width != rhs.size()) {
            append_range(rhs);
            push_back(root);
            return;
        }

        const auto width = static_cast<std::uint32_t>(rhs.size());
        if (width == 1) data_.push_back(rhs.front());
        else data_.insert(end(), rhs.begin(), rhs.end());
        auto& left = data_[lhs - 1].links;
        left.parent = width + 1;
        left.next = width;
        auto& right = back().links;
        right.parent = 1;
        right.next = 0;
        root.links = {total, width + 1, 0, 0};
        data_.push_back(root);
    }

    constexpr void assign_range(std::span<const Node> nodes)
    {
        index_of(nodes.size());
        data_.assign(nodes.begin(), nodes.end());
    }
    // Editing a subtree invalidates ancestor edges. Only explicit structural
    // edits use this path. Appending a parent touches just its direct children.
    constexpr void relink()
    {
        for (std::size_t i = 0; i < size(); ++i) attach(i);
    }
    constexpr void erase(typename storage::const_iterator from, typename storage::const_iterator to)
    {
        data_.erase(from, to);
        relink();
    }
    constexpr void insert(typename storage::const_iterator at, Node node)
    {
        index_of(size() + 1);
        data_.insert(at, node);
        relink();
    }
    constexpr void resize(std::size_t n) { data_.resize(index_of(n)); relink(); }
    constexpr void pop_back() { data_.pop_back(); relink(); }
};

// Validate from the leaves upwards before following any untrusted forward
// edge. Each child must cover exactly the previous contiguous subtree.
template<class Node>
constexpr bool valid_links(std::span<const Node> nodes)
{
    if (nodes.empty()) return true;
    if (nodes.size() >= id{}.value || nodes.back().links.width != nodes.size()
        || nodes.back().links.parent || nodes.back().links.next) return false;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& node = nodes[i];
        auto start = i;
        std::size_t next = 0;
        for (auto n = node.arity(); n; --n) {
            if (!start) return false;
            const auto pos = start - 1;
            const auto& child = nodes[pos];
            if (child.links.parent != i - pos || child.links.next != (next ? next - pos : 0)
                || child.links.width > start) return false;
            if constexpr (requires { child.odd; })
                if (child.odd != bool((n - 1) % 2)) return false;
            next = pos;
            start -= child.links.width;
        }
        if (node.links.width != i - start + 1 || node.links.first != (start == i ? 0 : i - next))
            return false;
    }
    return true;
}

// Child slices share the parent's backing store and can be rendered alone.
// Callers validate externally constructed trees before navigating them.
template<class Node>
constexpr std::span<const Node> child(std::span<const Node> tree, std::size_t index)
{
    if (tree.empty() || !tree.back().links.first) return {};
    auto pos = tree.size() - 1 - tree.back().links.first;
    for (; index; --index) {
        if (!tree[pos].links.next) return {};
        pos += tree[pos].links.next;
    }
    const auto width = tree[pos].links.width;
    return tree.subspan(pos + 1 - width, width);
}

// Validated trees take at most two visits per node, with no recursion or
// scratch stack. A slice can be rendered independently of its outer parent.
template<class Node, class Enter, class Between, class Leave>
constexpr void traverse(std::span<const Node> nodes, Enter enter, Between between, Leave leave)
{
    if (nodes.empty()) return;
    auto root = nodes.size() - 1;
    auto i = root;
    for (;;) {
        enter(nodes[i]);
        if (auto delta = nodes[i].links.first) {
            i -= delta;
            continue;
        }
        for (;;) {
            leave(nodes[i]);
            if (i == root) return;
            const auto edge = nodes[i].links;
            if (edge.next) {
                between(nodes[i + edge.parent], nodes[i + edge.next]);
                i += edge.next;
                break;
            }
            i += edge.parent;
        }
    }
}

} // namespace refql::sql::ast

#endif // REFQL_SQL_AST_BRANCHES_H
