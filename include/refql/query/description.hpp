#ifndef REFQL_DESCRIPTION_H
#define REFQL_DESCRIPTION_H

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <refql/metadata.hpp>

namespace refql {

struct source_description
{
    table_metadata table;
    const void* cte = nullptr;
    std::size_t binding = std::dynamic_extent;
};

struct column_ref
{
    std::size_t source_index;
    std::size_t field_index;
    constexpr bool operator==(const column_ref&) const = default;
};

enum class join_kind { inner, left };

enum class aggregate_kind { none, count_rows, count, count_distinct, minimum, maximum, sum, average };

// Domains for operations that consume a typed value. Counts only test
// presence and need no conversion. These describe C++ types, not SQL types.
enum class aggregate_input
{
    none, i8, u8, i16, u16, i32, u32, i64, u64, real32, real64, text, timestamp, boolean
};

enum class arithmetic_op { none, add, subtract, multiply, divide, expression, column };

// Postfix value programs are independent of SQL and bound parameter values.
// Field and parameter leaves push one value. Operators consume their children
// in left-to-right order. Parameter leaves follow the query's binding order.
enum class value_operation {
    field, parameter, add, subtract, multiply, divide, modulo, negate,
    coalesce, nullif, conditional, predicate, convert,
    lower, upper, length, trim, concat, substring, replace,
    absolute, round, floor, ceil,
    equal, not_equal, less, less_equal, greater, greater_equal, is_null, is_not_null,
    logical_not, logical_and, logical_or, reduction, group_key, related_count
};

struct value_node
{
    value_operation operation;
    aggregate_input domain;
    column_ref column{};
    std::size_t arguments = 0; // Variadic functions and CASE.
    constexpr bool operator==(const value_node&) const = default;
};

using value_program = std::vector<value_node>;
struct relationship_condition;

struct value_description
{
    std::span<const value_node> nodes;
    std::span<const relationship_condition> conditions;
    constexpr value_description(std::span<const value_node> program = {},
                                std::span<const relationship_condition> tests = {})
        : nodes(program), conditions(tests) {}
    constexpr value_description(const value_program& program) : nodes(program) {}
    std::size_t parameters() const;
};

struct calculation
{
    arithmetic_op operation = arithmetic_op::none;
    column_ref left{};
    column_ref right{};
    bool parameter = false;
    aggregate_input domain = aggregate_input::none;
    constexpr bool operator==(const calculation&) const = default;
};

enum class window_kind
{
    none, aggregate, row_number, rank, dense_rank, percent_rank, cume_dist,
    ntile, lag, lead, first_value, last_value, nth_value
};

enum class frame_edge { unspecified, unbounded_preceding, preceding, current_row, following, unbounded_following };

constexpr bool has_offset(frame_edge edge)
{
    return edge == frame_edge::preceding || edge == frame_edge::following;
}

constexpr bool has_argument(window_kind kind)
{
    using enum window_kind;
    return kind == lag || kind == lead || kind == nth_value || kind == ntile;
}

struct projection_term
{
    column_ref column{}; // Unused for count_rows.
    aggregate_kind aggregate = aggregate_kind::none;
    aggregate_input input = aggregate_input::none;
    calculation arithmetic{};
    window_kind window = window_kind::none;
    bool related_count = false;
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
    like,
    relationship, // column selects the outer source and the local condition index.
    after_ranges, // Indexed keyset with mixed directions or optional fields.
    after_order, // Strict lexicographic boundary on the entire ORDER BY list.
};

// Join i introduces source i + 1. Either endpoint can be the new source.
struct join_term
{
    join_kind kind;
    column_ref foreign_key;
    column_ref target;
    bool explicit_on = false;
    expression_op comparison = expression_op::equal;
    bool continuation = false; // Another AND comparison on the current ON clause.
    constexpr bool operator==(const join_term&) const = default;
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
    std::uint32_t nulls = 0; // after_ranges omits operands at these order positions.
    // A structural sentinel keeps expression_node usable in define_static_array.
    column_ref other{std::dynamic_extent, 0};
    constexpr bool compares_fields() const { return other.source_index != std::dynamic_extent; }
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
    // Refers to the next ordered_counts entry, a correlated count or scalar program.
    bool related_count = false;
    constexpr bool operator==(const sort_term&) const = default;
    constexpr projection_term expression() const { return {column, aggregate, input}; }
};

namespace detail {

constexpr bool complete_key_order(table_metadata table, std::span<const sort_term> order)
{
    if (order.empty() || table.key().empty())
        return false;
    auto last = order.back().column.field_index;
    if (table.key().size() == 1)
        return last == table.key_index;
    if (last >= table.columns.size() || !table.columns[last].primary_key)
        return false;
    for (auto part : table.key()) {
        bool found = false;
        for (auto term : order)
            found |= term.column.field_index == part;
        if (!found)
            return false;
    }
    return true;
}

// The final key makes the ordering unique. A single strict row comparison
// is equivalent to the expanded predicate only under these conditions.
constexpr bool comparable_order(table_metadata table, std::span<const sort_term> order)
{
    if (order.size() < 2 || !complete_key_order(table, order))
        return false;
    for (auto term : order) {
        auto [source, field] = term.column;
        if (source != 0 || field >= table.columns.size() || table.columns[field].nullable
            || term.aggregate != aggregate_kind::none || term.direction != order.front().direction)
            return false;
    }
    return true;
}

// Match an index prefix in either scan direction. A native nullable
// ascending index only works where the database sorts NULLs first.
constexpr bool indexed_order(table_metadata table, std::span<const sort_term> order,
                             bool native_nulls_first = true)
{
    if (order.size() < 2 || order.size() > 32 || !complete_key_order(table, order)
        || table.key_index >= table.columns.size() || table.columns[table.key_index].nullable)
        return false;
    for (auto index : table.composite_indexes) {
        if (index.columns.size() < order.size())
            continue;
        bool reverse = false;
        std::size_t i = 0;
        for (auto term : order) {
            auto [source, field] = term.column;
            if (source || term.aggregate != aggregate_kind::none || field >= table.columns.size()
                || index.columns[i] != field || (!native_nulls_first && table.columns[field].nullable
                    && index.order(i) == index_order::native))
                break;
            bool inverted = (index.order(i) == index_order::descending)
                         != (term.direction == sort_direction::descending);
            if (i && reverse != inverted)
                break;
            reverse = inverted;
            ++i;
        }
        if (i == order.size())
            return true;
    }
    return false;
}

} // namespace detail

struct window_description
{
    std::span<const column_ref> partition;
    std::span<const sort_term> ordering;
    frame_edge first = frame_edge::unspecified;
    frame_edge last = frame_edge::unspecified;
    std::span<const relationship_condition> expressions{};
};

// A relationship subquery owns its shape. Source descriptions point to
// static reflected metadata. Runtime values live in the enclosing builder.
struct correlation_term
{
    std::size_t outer;
    column_ref inner;
    bool operator==(const correlation_term&) const = default;
};

enum class relationship_test { exists, missing, count, scalar, reduction };
enum class relationship_issue { none, modifiers, unsupported_operand, count_overflow };

struct relationship_condition
{
    relationship_test test = relationship_test::exists;
    relationship_issue issue = relationship_issue::none;
    expression_op comparison = expression_op::equal;
    std::span<const source_description> sources{};
    std::vector<join_term> joins;
    std::vector<correlation_term> correlation;
    std::vector<expression_node> predicate;
    std::vector<relationship_condition> nested;
    value_program scalar;
    // A reduction owns an optional computed input followed by an optional filter.
    projection_term reduction{};
    std::size_t outer_source = 0; // Parent of an embedded related_count.

    value_description expression() const { return {scalar, nested}; }

    std::size_t parameters() const
    {
        if (test == relationship_test::scalar)
            return expression().parameters();
        std::size_t count = 0;
        if (test == relationship_test::reduction)
            for (const auto& item : nested) count += item.parameters();
        for (auto& node : predicate)
            count += node.operand_count;
        return count;
    }

    bool operator==(const relationship_condition& other) const
    {
        return test == other.test && issue == other.issue && comparison == other.comparison
            && sources.data() == other.sources.data() && sources.size() == other.sources.size()
            && joins == other.joins && correlation == other.correlation
            && predicate == other.predicate && nested == other.nested && scalar == other.scalar
            && reduction == other.reduction && outer_source == other.outer_source;
    }
};

inline std::size_t value_description::parameters() const
{
    std::size_t count = 0;
    for (auto& node : nodes)
        count += node.operation == value_operation::parameter;
    for (auto& condition : conditions)
        count += condition.parameters();
    return count;
}

struct query_combination;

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
    bool distinct = false;
    const query_combination* combination = nullptr;
    // One entry per OVER expression in projection order.
    std::span<const window_description> windows{};
    std::span<const relationship_condition> relationships{};
    std::span<const relationship_condition> projected_counts{};
    std::span<const relationship_condition> ordered_counts{};
    std::span<const value_description> expressions{};
    // A grouping entry with source_index == dynamic_extent indexes these programs.
    std::span<const relationship_condition> key_expressions{};
    std::span<const relationship_condition> having_expressions{};
    bool duplicate_key = false;
};

enum class combination_kind { union_all, union_distinct, intersect, except, exists, not_exists, in, probe, with };

// Borrowed for synchronous dispatch, just like the source and predicate spans.
struct query_combination
{
    combination_kind kind;
    select_description left;
    select_description right{};
    column_ref outer{std::dynamic_extent, 0};
    column_ref inner{};
    // WITH wraps its body (left) and one definition (right).
    const void* cte = nullptr;
    std::span<const std::string_view> names{};
    bool recursive = false;
    std::span<const relationship_condition> operands{};
};

} // namespace refql

#endif // REFQL_DESCRIPTION_H
