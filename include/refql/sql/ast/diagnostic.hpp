#ifndef REFQL_SQL_AST_DIAGNOSTIC_H
#define REFQL_SQL_AST_DIAGNOSTIC_H

#include <refql/expected.hpp>
#include <refql/sql/ast/tree.hpp>

namespace refql::sql::ast {

struct parse_limits
{
    std::size_t max_input_bytes = 1024 * 1024;
    std::size_t max_tokens = 65536;
    std::size_t max_nodes = 65536;
    std::size_t max_depth = 128;
};

struct parse_options
{
    parse_limits limits{};
};

enum class parse_error_kind
{
    unexpected_character, unexpected_token, unexpected_end,
    unterminated_string, unterminated_identifier, unterminated_comment,
    invalid_number, invalid_blob, missing_operand, missing_parenthesis,
    unsupported_syntax, trailing_input, nesting_limit_exceeded,
    token_limit_exceeded, node_limit_exceeded, input_limit_exceeded
};

struct parse_error
{
    parse_error_kind kind;
    source_range source;
    std::string message;
    std::string expected;
    std::string actual;
};

using parse_result = refql::expected<tree, parse_error>;

} // namespace refql::sql::ast

#endif // REFQL_SQL_AST_DIAGNOSTIC_H
