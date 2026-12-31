#ifndef REFQL_SQL_AST_NODE_H
#define REFQL_SQL_AST_NODE_H

#include <cstdint>
#include <limits>
#include <optional>
#include <variant>

namespace refql::sql::ast {

// Identifiers are local to a single tree. The reserved value denotes no node.
struct id
{
    std::uint32_t value = std::numeric_limits<std::uint32_t>::max();
    constexpr bool operator==(const id&) const = default;
};

struct source_range
{
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
    constexpr bool operator==(const source_range&) const = default;
};

// Text retains the original SQL spelling, including quotes and escapes.
struct text_id { source_range spelling; };
struct child_range { std::uint32_t offset, count; };

enum class literal_kind { null, boolean, integer, real, text, blob };
enum class special_value_kind { current_date, current_time, current_timestamp };
enum class unary_operator { positive, negative, logical_not, bitwise_not };
enum class binary_operator
{
    add, subtract, multiply, divide, modulo, concat,
    equal, not_equal, less, less_equal, greater, greater_equal, logical_and, logical_or
};

struct literal { literal_kind kind; text_id value; };
struct column { text_id name; };
struct unary { unary_operator operation; id operand; };
struct binary { binary_operator operation; id left, right; };
struct function { text_id name; child_range arguments; };
struct cast { id operand; text_id type; };
struct case_
{
    std::optional<id> operand;
    child_range branches; // Alternating WHEN and THEN children, in source order.
    std::optional<id> fallback;
};
struct null_test { id operand; bool negated; };
struct between { id operand, lower, upper; bool negated; };
struct in { id operand; child_range values; bool negated; };
struct special { special_value_kind kind; };

using node_value = std::variant<literal, column, unary, binary, function, cast, case_,
                                null_test, between, in, special>;

struct node
{
    node_value value;
    source_range source;
};

} // namespace refql::sql::ast

#endif // REFQL_SQL_AST_NODE_H
