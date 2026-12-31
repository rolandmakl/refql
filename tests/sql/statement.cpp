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

    // Depth is independent of the C++ stack. The arena can be exhausted
    // without affecting the default-storage tree.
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
}
