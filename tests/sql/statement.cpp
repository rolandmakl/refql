#include <refql/sql/ast/statement.hpp>

#include <array>
#include <limits>

namespace ast = refql::sql::ast;
using op = ast::value_operation;
constexpr auto domain = ast::aggregate_input::i32;

constexpr bool linked()
{
    ast::scalar_tree a{{op::field, domain, {0, 1}}, {op::parameter, domain}, {op::add, domain}};
    ast::scalar_tree b{{op::parameter, domain}, {op::negate, domain}};
    a.append_range(b);
    a.push_back({op::divide, domain});
    auto nodes = std::span<const ast::scalar_node>(a);
    if (!ast::valid_links(nodes) || ast::child(nodes, 0).size() != 3 ||
        ast::child(nodes, 1).size() != 2 || !ast::child(nodes, 2).empty()) return false;
    std::array<op, 6> order{};
    unsigned index = 0, between = 0, leave = 0;
    ast::traverse(nodes, [&](auto& n) { order[index++] = n.operation; },
        [&](auto&, auto&) { ++between; }, [&](auto&) { ++leave; });
    return order == std::array{op::divide, op::add, op::field, op::parameter, op::negate, op::parameter}
        && between == 2 && leave == 6;
}

static_assert(linked());

constexpr bool binary_predicates()
{
    using enum ast::expression_op;
    ast::predicate_tree left{{is_null}, {logical_not}};
    const ast::predicate_tree right{{is_null}, {is_not_null}, {logical_or}};
    auto expected = left;
    expected.append_range(right);
    expected.push_back({logical_and});
    left.combine(right, {logical_and});
    if (left != expected || !ast::valid_links(std::span<const ast::predicate_node>(right))) return false;
    left.combine(left, {logical_or});
    auto copy = expected;
    expected.append_range(copy);
    expected.push_back({logical_or});
    if (left != expected || !ast::valid_links(std::span<const ast::predicate_node>(left))) return false;

    // A plausible root width must never hide an invalid interior edge.
    auto bad = right;
    bad.front().links.parent = 0;
    left.combine(bad, {logical_and});
    if (ast::valid_links(std::span<const ast::predicate_node>(left))) return false;
    ast::predicate_tree incomplete;
    incomplete.combine(right, {logical_or});
    return !ast::valid_links(std::span<const ast::predicate_node>(incomplete));
}

static_assert(binary_predicates());
static_assert(sizeof(ast::scalar_node) <= 32);
static_assert(sizeof(ast::predicate_node) <= 64);
static_assert(sizeof(ast::column_id) == 8);
static_assert(sizeof(ast::projection_term) <= 24);

int main()
{
    std::array<std::byte, 8192> bytes;
    std::pmr::monotonic_buffer_resource resource(bytes.data(), bytes.size(), std::pmr::null_memory_resource());
    ast::scalar_tree tree(resource);
    tree.reserve(32);
    for (unsigned i = 0; i < 31; ++i) tree.push_back({op::field, domain, {0, i}});
    tree.push_back({op::coalesce, domain, {}, 31});
    auto copy = tree;
    auto moved = std::move(tree);
    if (moved.resource() != &resource || copy.resource() != &resource || moved != copy) return 1;
    auto nodes = std::span<const ast::scalar_node>(copy);
    if (!ast::valid_links(nodes) || ast::child(nodes, 30).front().column.field_index != 30) return 2;
    for (auto member : {&ast::edges::first, &ast::edges::next, &ast::edges::width, &ast::edges::parent}) {
        auto& link = copy[7].links.*member;
        auto previous = link;
        link = std::numeric_limits<std::uint32_t>::max();
        if (ast::valid_links(nodes)) return 3;
        link = previous;
    }
    copy[3].odd = false;
    if (ast::valid_links(nodes)) return 4;
    if (!ast::valid_links(std::span<const ast::scalar_node>(moved))) return 5;
    try {
        ast::column_id bad{0, ast::id{}.value};
        (void)bad;
        return 6;
    } catch (const std::length_error&) {}

    ast::predicate_tree combined(resource);
    combined.push_back({ast::expression_op::is_null});
    combined.reserve_append(2);
    auto first = &combined.front();
    const ast::predicate_tree leaf{{ast::expression_op::is_null}};
    combined.combine(leaf, {ast::expression_op::logical_and});
    if (first != &combined.front() || !ast::valid_links(std::span<const ast::predicate_node>(combined))) return 10;
    try {
        combined.reserve_append(std::numeric_limits<std::size_t>::max());
        return 11;
    } catch (const std::length_error&) {}
    if (combined.size() != 3 || combined.resource() != &resource) return 12;

    // A failed growth must leave the previous links and allocator intact.
    alignas(ast::predicate_node) std::array<std::byte, sizeof(ast::predicate_node)> one;
    std::pmr::monotonic_buffer_resource tight(one.data(), one.size(), std::pmr::null_memory_resource());
    ast::predicate_tree limited(tight);
    limited.push_back(leaf.front());
    try {
        limited.combine(combined, {ast::expression_op::logical_or});
        return 13;
    } catch (const std::bad_alloc&) {}
    if (limited.resource() != &tight || limited != leaf) return 14;

    // Depth is independent of the C++ stack.
    ast::predicate_tree deep;
    deep.reserve(100001);
    deep.push_back({ast::expression_op::is_null});
    for (int i = 0; i < 100000; ++i) deep.push_back({ast::expression_op::logical_not});
    auto filter = std::span<const ast::predicate_node>(deep);
    if (!ast::valid_links(filter)) return 7;
    unsigned enters = 0, leaves = 0;
    ast::traverse(filter, [&](auto&) { ++enters; }, [](auto&, auto&) {}, [&](auto&) { ++leaves; });
    if (enters != filter.size() || enters != leaves) return 8;
    deep.push_back({ast::expression_op::logical_or});
    if (ast::valid_links(std::span<const ast::predicate_node>(deep))) return 9;
    auto chain = leaf;
    for (int i = 0; i < 50000; ++i) chain.combine(leaf, {ast::expression_op::logical_and});
    if (chain.size() != 100001 || !ast::valid_links(std::span<const ast::predicate_node>(chain))) return 15;
}
