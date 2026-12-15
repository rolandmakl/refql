#pragma once

#include <cstddef>
#include <span>

namespace refql {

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
};

// Postfix order. Field indexes address persisted columns. Comparison slots
// start at one. IN consumes operand_count slots starting at operand_index.
// Empty membership and operations without values have operand_index zero.
struct expression_node
{
    expression_op operation;
    std::size_t field_index = 0;
    std::size_t operand_index = 0;
    std::size_t operand_count = 0;
};

enum class sort_direction { ascending, descending };

struct sort_term
{
    std::size_t field_index;
    sort_direction direction;
};

struct projection_term
{
    std::size_t field_index;
};

struct select_description
{
    std::span<const expression_node> predicate;
    std::span<const sort_term> ordering;
    bool has_limit;
    bool has_offset;
    // Empty selects the entire entity. Explicit fields are in output order.
    std::span<const projection_term> projection{};
};

} // namespace refql
