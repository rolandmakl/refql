#pragma once

#include <cstddef>
#include <span>

#include <refql/metadata.hpp>

namespace refql {

struct source_description
{
    table_metadata table;
};

struct column_ref
{
    std::size_t source_index;
    std::size_t field_index;
    constexpr bool operator==(const column_ref&) const = default;
};

enum class join_kind { inner, left };

// Join i introduces source i + 1. Either endpoint can be the new source.
struct join_term
{
    join_kind kind;
    column_ref foreign_key;
    column_ref target;
};

enum class aggregate_kind { none, count_rows, count, minimum, maximum, sum, average };

// Domains for operations that consume a typed value. Counts only test
// presence and need no conversion. These describe C++ types, not SQL types.
enum class aggregate_input
{
    none, i8, u8, i16, u16, i32, u32, i64, u64, real32, real64, text, timestamp
};

struct projection_term
{
    column_ref column{}; // Unused for count_rows.
    aggregate_kind aggregate = aggregate_kind::none;
    aggregate_input input = aggregate_input::none;
    constexpr bool operator==(const projection_term&) const = default;
};

enum class expression_op
{
    equal,
    not_equal,
    less,
    less_equal,
    greater,
    greater_equal,
    is_null,
    is_not_null,
    logical_not,
    logical_and,
    logical_or,
    in,
    after_order, // Strict lexicographic boundary on the entire ORDER BY list.
};

// Postfix order. Field indexes address persisted columns. Comparison slots
// start at one. IN consumes operand_count slots starting at operand_index.
// Empty membership and operations without values have operand_index zero.
struct expression_node
{
    expression_op operation;
    column_ref column{};
    std::size_t operand_index = 0;
    std::size_t operand_count = 0;
    aggregate_kind aggregate = aggregate_kind::none;
    aggregate_input input = aggregate_input::none;
    constexpr bool operator==(const expression_node&) const = default;
    constexpr projection_term expression() const { return {column, aggregate, input}; }
};

enum class sort_direction { ascending, descending };

struct sort_term
{
    column_ref column;
    sort_direction direction;
    aggregate_kind aggregate = aggregate_kind::none;
    aggregate_input input = aggregate_input::none;
    constexpr bool operator==(const sort_term&) const = default;
    constexpr projection_term expression() const { return {column, aggregate, input}; }
};

namespace detail {

// The final key makes the ordering unique. A single strict row comparison
// is equivalent to the expanded predicate only under these conditions.
constexpr bool comparable_order(table_metadata table, std::span<const sort_term> order)
{
    if (order.size() < 2 || order.back().column.field_index != table.key_index)
        return false;
    for (auto term : order) {
        auto [source, field] = term.column;
        if (source != 0 || field >= table.columns.size() || table.columns[field].nullable
            || term.aggregate != aggregate_kind::none || term.direction != order.front().direction)
            return false;
    }
    return true;
}

} // namespace detail

struct select_description
{
    std::span<const expression_node> predicate;
    std::span<const sort_term> ordering;
    bool has_limit;
    bool has_offset;
    // Empty selects the entire entity for one ungrouped source. Joined
    // and grouped queries require explicit expressions in output order.
    std::span<const projection_term> projection{};
    std::span<const source_description> sources{};
    std::span<const join_term> joins{};
    std::span<const column_ref> grouping{};
    // HAVING continues the one-based parameter numbering from WHERE.
    std::span<const expression_node> having{};
};

} // namespace refql
