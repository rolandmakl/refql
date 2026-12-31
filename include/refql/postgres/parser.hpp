#ifndef REFQL_POSTGRES_PARSER_H
#define REFQL_POSTGRES_PARSER_H

#include <refql/sql/ast/detail/parser.hpp>
#include <refql/sql/ast/resolution.hpp>
#include <refql/postgres/operations.hpp>

namespace refql::postgres {

class connection;

[[nodiscard]] sql::ast::resolution_result resolve_expression(
    sql::ast::tree_view, const table_definition&, sql::ast::resolution_options = {});
[[nodiscard]] result<std::string> render_expression(const sql::ast::resolved_tree&);

[[nodiscard]] result<std::vector<sql::ast::schema_expression>> execute_inspect_expressions(
    connection&, std::string_view table, sql::ast::parse_options);

namespace detail {
inline constexpr sql::ast::detail::syntax expression_rules{.nested_comments = true, .double_colon = true};
} // namespace detail

/// Parse a single PostgreSQL expression without a connection. The result owns its source.
[[nodiscard]] constexpr sql::ast::parse_result parse_expression(
    std::string_view input, sql::ast::parse_options options = {})
{
    return sql::ast::detail::parse(input, detail::expression_rules, options);
}

} // namespace refql::postgres

#endif // REFQL_POSTGRES_PARSER_H
