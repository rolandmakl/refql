#ifndef REFQL_SQL_AST_STATEMENT_H
#define REFQL_SQL_AST_STATEMENT_H

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <refql/metadata.hpp>
#include <refql/decimal.hpp>
#include <refql/sql/ast/branches.hpp>
#include <refql/sql/ast/tree.hpp>

namespace refql::detail { template<auto> struct schema_token; }

namespace refql::sql::ast {

struct source
{
    table_metadata table;
    const void* cte = nullptr;
    std::size_t binding = std::dynamic_extent;
};

struct column_id
{
    static constexpr auto computed = id{}.value;
    std::uint32_t source_index{}, field_index{};
    constexpr column_id() = default;
    constexpr column_id(std::size_t source, std::size_t field)
        : source_index(source == std::dynamic_extent ? computed : index_of(source)),
          field_index(index_of(field)) {}
    constexpr bool operator==(const column_id&) const = default;
};

enum class join_kind : std::uint8_t { inner, left };

enum class aggregate_kind : std::uint8_t { none, count_rows, count, count_distinct, minimum, maximum, sum, average };

// Domains for operations that consume a typed value. Counts only test
// presence and need no conversion. These describe C++ types, not SQL types.
enum class aggregate_input : std::uint8_t
{
    none, i8, u8, i16, u16, i32, u32, i64, u64, real32, real64, text, timestamp, boolean,
    date, clock_time, timestamp_ms, timestamp_us,
    span_days, span_hours, span_minutes, span_seconds, span_ms, span_us,
    decimal_first, decimal_last = decimal_first + 18,
    json_text, json_binary, json_category
};

constexpr bool document_domain(aggregate_input d)
{
    return d == aggregate_input::json_text || d == aggregate_input::json_binary;
}

constexpr bool decimal_domain(aggregate_input d)
{
    return d >= aggregate_input::decimal_first && d <= aggregate_input::decimal_last;
}

constexpr aggregate_input decimal_domain(unsigned scale)
{
    return scale <= 18 ? aggregate_input(unsigned(aggregate_input::decimal_first) + scale) : aggregate_input::none;
}

constexpr unsigned decimal_scale(aggregate_input d)
{
    return decimal_domain(d) ? unsigned(d) - unsigned(aggregate_input::decimal_first) : 0;
}

enum class assignment_kind : std::uint8_t { parameter, expression, column };

// Checked scalar trees retain the exact C++ domain of every operation.
// Leaves in storage order follow the query writer's parameter order.
enum class value_operation : std::uint8_t {
    field, parameter, add, subtract, multiply, divide, modulo, negate,
    coalesce, nullif, conditional, predicate, convert,
    lower, upper, length, trim, concat, substring, replace,
    absolute, round, floor, ceil,
    equal, not_equal, less, less_equal, greater, greater_equal, is_null, is_not_null,
    logical_not, logical_and, logical_or, reduction, group_key, related_count, schema_value,
    statement_time, extract_year, extract_month, extract_day, extract_weekday, extract_ordinal,
    extract_hour, extract_minute, extract_second, extract_microsecond, date_part, time_part,
    start_week, start_month, start_quarter, start_year,
    floor_day, floor_hour, floor_minute, floor_second, floor_ms, floor_us,
    time_cast, span_cast, ticks, temporal_add, temporal_subtract, add_days, add_months, add_years,
    decimal_add, decimal_subtract, decimal_multiply, decimal_divide, decimal_rescale,
    json_value, json_at, json_type, json_exists, json_is_null, json_array_length,
    json_set, json_insert, json_replace, json_remove, json_append, json_array_insert, json_convert
};

// Only the typed schema builder can publish a native expression. Its
// immutable spelling and column positions have static storage duration.
class schema_fragment
{
    template<auto> friend struct refql::detail::schema_token;
    consteval schema_fragment(tree_view input, std::span<const std::size_t> positions)
        : expression(input), fields(positions) {}
public:
    const tree_view expression;
    const std::span<const std::size_t> fields;
};

struct scalar_node
{
    value_operation operation;
    aggregate_input domain;
    bool odd : 1 = false; // Alternating CASE arms, set when attached.
    bool native_test : 1 = false;
    rounding mode = rounding::exact;
    std::uint32_t arguments = 0; // Source position for schema_value.
    union {
        column_id column{};
        const schema_fragment* fragment;
    };
    edges links{};
    constexpr scalar_node() = default;
    constexpr scalar_node(value_operation op, aggregate_input type, column_id field = {}, std::size_t count = 0)
        : operation(op), domain(type), arguments(index_of(count)), column(field) { if (op == value_operation::schema_value) fragment = nullptr; }
    constexpr scalar_node(aggregate_input type, std::size_t source, const schema_fragment& input)
        : operation(value_operation::schema_value), domain(type), arguments(index_of(source)), fragment(&input) {}

    constexpr void attach_child(const scalar_node& child)
    {
        using enum value_operation;
        if (operation >= equal && operation <= logical_or)
            native_test |= child.operation == schema_value || child.native_test;
    }

    constexpr std::size_t arity() const
    {
        using enum value_operation;
        switch (operation) {
        case statement_time:
        case schema_value: case field: case parameter: case predicate: case reduction: case group_key: case related_count: return 0;
        case extract_year: case extract_month: case extract_day: case extract_weekday: case extract_ordinal:
        case extract_hour: case extract_minute: case extract_second: case extract_microsecond:
        case date_part: case time_part: case start_week: case start_month: case start_quarter: case start_year:
        case floor_day: case floor_hour: case floor_minute: case floor_second: case floor_ms: case floor_us:
        case decimal_rescale: case time_cast: case span_cast: case ticks:
        case negate: case convert: case lower: case upper: case length: case trim:
        case absolute: case floor: case ceil: case is_null: case is_not_null: case logical_not:
            return 1;
        case json_value: case json_at: case json_type: case json_exists: case json_is_null: case json_array_length:
        case json_set: case json_insert: case json_replace: case json_remove: case json_append: case json_array_insert:
        case json_convert:
        case conditional: case coalesce: case substring: case concat: return arguments;
        case replace: return 3;
        default: return 2;
        }
    }
    constexpr bool operator==(const scalar_node& other) const
    {
        return operation == other.operation && domain == other.domain && mode == other.mode && odd == other.odd && native_test == other.native_test
            && arguments == other.arguments && links == other.links
            && (operation == value_operation::schema_value ? fragment == other.fragment : column == other.column);
    }
};

using scalar_tree = branches<scalar_node>;
struct condition;

struct scalar_view
{
    std::span<const scalar_node> nodes;
    std::span<const condition> conditions;
    constexpr scalar_view(std::span<const scalar_node> program = {},
                          std::span<const condition> tests = {})
        : nodes(program), conditions(tests) {}
    constexpr scalar_view(const scalar_tree& program) : nodes(program) {}
    std::size_t parameters() const;
};

struct assignment_input
{
    assignment_kind operation = assignment_kind::parameter;
    column_id column{};
    aggregate_input domain = aggregate_input::none;
    std::uint32_t expression_index = 0;
    constexpr bool operator==(const assignment_input&) const = default;
};

enum class window_kind : std::uint8_t
{
    none, aggregate, row_number, rank, dense_rank, percent_rank, cume_dist,
    ntile, lag, lead, first_value, last_value, nth_value
};

enum class frame_edge : std::uint8_t { unspecified, unbounded_preceding, preceding, current_row, following, unbounded_following };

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
    column_id column{}; // Unused for count_rows.
    aggregate_kind aggregate = aggregate_kind::none;
    aggregate_input input = aggregate_input::none;
    window_kind window = window_kind::none;
    bool related_count = false;
    aggregate_input domain = aggregate_input::none;
    rounding mode = rounding::exact;
    // A computed term points to a scalar tree, a count to a subquery.
    // Either a column or a computed value can have a window child.
    std::uint32_t value_index = 0;
    std::uint32_t window_index = 0;
    constexpr bool computed() const { return domain != aggregate_input::none; }
    constexpr bool operator==(const projection_term&) const = default;
};

enum class expression_op : std::uint8_t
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
    column_id foreign_key;
    column_id target;
    bool explicit_on = false;
    expression_op comparison = expression_op::equal;
    bool continuation = false; // Another AND comparison on the current ON clause.
    constexpr bool operator==(const join_term&) const = default;
};

// Relative edges address children. Field indexes address persisted columns. Comparison slots
// start at one. IN consumes operand_count slots starting at operand_index.
// Empty membership and operations without values have operand_index zero.
struct predicate_node
{
    expression_op operation;
    column_id column{};
    std::size_t operand_index = 0;
    std::size_t operand_count = 0;
    aggregate_kind aggregate = aggregate_kind::none;
    aggregate_input input = aggregate_input::none;
    std::uint32_t nulls = 0; // after_ranges omits operands at these order positions.
    // A structural sentinel keeps predicate_node usable in define_static_array.
    column_id other{std::dynamic_extent, 0};
    edges links{};
    constexpr std::size_t arity() const
    {
        using enum expression_op;
        return operation == logical_not ? 1 : operation == logical_and || operation == logical_or ? 2 : 0;
    }
    constexpr bool compares_fields() const { return other.source_index != column_id::computed; }
    constexpr bool operator==(const predicate_node&) const = default;
    constexpr projection_term expression() const { return {column, aggregate, input}; }
};

using predicate_tree = branches<predicate_node>;

enum class sort_direction : std::uint8_t { ascending, descending };

struct sort_term
{
    column_id column;
    sort_direction direction;
    aggregate_kind aggregate = aggregate_kind::none;
    aggregate_input input = aggregate_input::none;
    // Refers to the next ordered_counts entry, a correlated count or scalar program.
    bool related_count = false;
    constexpr bool operator==(const sort_term&) const = default;
    constexpr projection_term expression() const { return {column, aggregate, input}; }
};

struct window_spec
{
    std::span<const column_id> partition;
    std::span<const sort_term> ordering;
    frame_edge first = frame_edge::unspecified;
    frame_edge last = frame_edge::unspecified;
    std::span<const condition> expressions{};
};

// A relationship subquery owns its shape. Source descriptions point to
// static reflected metadata. Runtime values live in the enclosing builder.
struct correlation_term
{
    std::size_t outer;
    column_id inner;
    bool operator==(const correlation_term&) const = default;
};

enum class relationship_test : std::uint8_t { exists, missing, count, scalar, reduction };
enum class relationship_issue : std::uint8_t { none, modifiers, unsupported_operand, count_overflow };

struct condition
{
    relationship_test test = relationship_test::exists;
    relationship_issue issue = relationship_issue::none;
    expression_op comparison = expression_op::equal;
    std::span<const source> sources{};
    std::vector<join_term> joins;
    std::vector<correlation_term> correlation;
    predicate_tree predicate;
    std::vector<condition> nested;
    scalar_tree scalar;
    // A reduction owns an optional computed input followed by an optional filter.
    projection_term reduction{};
    std::size_t outer_source = 0; // Parent of an embedded related_count.

    scalar_view expression() const { return {scalar, nested}; }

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

    bool operator==(const condition& other) const
    {
        return test == other.test && issue == other.issue && comparison == other.comparison
            && sources.data() == other.sources.data() && sources.size() == other.sources.size()
            && joins == other.joins && correlation == other.correlation
            && predicate == other.predicate && nested == other.nested && scalar == other.scalar
            && reduction == other.reduction && outer_source == other.outer_source;
    }
};

inline std::size_t scalar_view::parameters() const
{
    std::size_t count = 0;
    for (auto& node : nodes)
        count += node.operation == value_operation::parameter;
    for (auto& condition : conditions)
        count += condition.parameters();
    return count;
}

struct set_operation;

// Statement nodes borrow contiguous, homogeneous child ranges. A compound
// branches to two complete statements. No renderer builds a second tree.
struct select_statement
{
    std::span<const predicate_node> predicate;
    std::span<const sort_term> ordering;
    bool has_limit = false;
    bool has_offset = false;
    // Empty selects the entire entity for one ungrouped source. Joined
    // and grouped queries require explicit expressions in output order.
    std::span<const projection_term> projection{};
    std::span<const source> sources{};
    std::span<const join_term> joins{};
    std::span<const column_id> grouping{};
    // HAVING continues the one-based parameter numbering from WHERE.
    std::span<const predicate_node> having{};
    bool distinct = false;
    const set_operation* combination = nullptr;
    // One entry per OVER expression in projection order.
    std::span<const window_spec> windows{};
    std::span<const condition> relationships{};
    std::span<const condition> projected_counts{};
    std::span<const condition> ordered_counts{};
    std::span<const scalar_view> expressions{};
    // A grouping entry with source_index == column_id::computed indexes these programs.
    std::span<const condition> key_expressions{};
    std::span<const condition> having_expressions{};
    bool duplicate_key = false;
};

enum class combination_kind : std::uint8_t { union_all, union_distinct, intersect, except, exists, not_exists, in, probe, with };

// Borrowed for synchronous dispatch, just like the source and predicate spans.
struct set_operation
{
    combination_kind kind;
    select_statement left;
    select_statement right{};
    column_id outer{std::dynamic_extent, 0};
    column_id inner{};
    // WITH wraps its body (left) and one definition (right).
    const void* cte = nullptr;
    std::span<const std::string_view> names{};
    bool recursive = false;
    std::span<const condition> operands{};
};

enum class crud_operation : std::uint8_t { insert, find, list, update, erase };
enum class bulk_output : std::uint8_t { keys, count };

struct mutation_statement;

struct insert_statement
{
    table_metadata table;
    std::span<const std::size_t> columns;
    std::size_t conflict = std::dynamic_extent;
    bool ignore = false;
    const select_statement* source = nullptr;
    std::span<const projection_term> returning{};
    std::span<const std::size_t> conflict_columns{};
    std::span<const scalar_view> returning_expressions{};
    // Borrowed during dispatch. Source 0 is the stored row, 1 the incoming row.
    const mutation_statement* on_conflict = nullptr;
};

// Assignments bind first, in builder order. Predicate slots are local to WHERE.
struct mutation_statement
{
    table_metadata table;
    crud_operation kind;
    std::span<const std::size_t> assignments;
    std::span<const predicate_node> predicate;
    bool all_rows;
    std::span<const assignment_input> inputs{};
    std::span<const projection_term> returning{};
    std::span<const condition> relationships{};
    std::span<const condition> assignment_expressions{};
    std::span<const scalar_view> returning_expressions{};
};

// A record operation is an implicit projection or assignment over the
// complete symbol table. Repetition describes bulk VALUES without making
// one node per row. Values stay in the separately owned writer.
struct record_statement
{
    table_metadata table;
    crud_operation kind;
    std::size_t count = 1;
    bulk_output output = bulk_output::keys;
};

// Parent positions are local to a bounded group. The result appends the
// position after the public projection, preserving its column indexes.
struct relationship_statement
{
    select_statement query;
    std::span<const column_id> match;
    std::size_t capacity;
};

struct create_view
{
    std::string_view name;
    std::span<const std::string_view> columns;
    const select_statement& body;
};

struct column_expression
{
    std::size_t index;
    tree_view expression;
    generation_storage storage = generation_storage::stored;
    bool epoch_seconds = false;
};

struct check_constraint
{
    std::string_view name;
    tree_view predicate;
};

struct index_term
{
    tree_view expression;
    index_order order{};
};

struct index_definition
{
    std::string_view name;
    std::span<const index_term> terms;
    tree_view predicate{};
    bool unique{};
};

template<class Type>
struct create_table : table_metadata
{
    std::span<const Type> types;
    std::span<const column_expression> expressions{};
    std::span<const check_constraint> checks{};
    std::span<const index_definition> indexes{};
};

} // namespace refql::sql::ast

#endif // REFQL_SQL_AST_STATEMENT_H
