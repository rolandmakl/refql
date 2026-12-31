#ifndef REFQL_SQLITE_PARSER_H
#define REFQL_SQLITE_PARSER_H

#include <refql/sql/ast/detail/parser.hpp>
#include <refql/sql/ast/resolution.hpp>
#include <refql/sqlite/table_definition.hpp>

namespace refql::sqlite {

class connection;

[[nodiscard]] sql::ast::resolution_result resolve_expression(
    sql::ast::tree_view, const table_definition&, sql::ast::resolution_options = {});
[[nodiscard]] result<std::string> render_expression(const sql::ast::resolved_tree&);

[[nodiscard]] result<std::vector<sql::ast::schema_expression>> execute_inspect_expressions(
    connection&, std::string_view table, sql::ast::parse_options);

namespace detail {
inline constexpr sql::ast::detail::syntax expression_rules{
    .cr_ends_comment = false,
    .alternative_quotes = true,
    .hex_blobs = true,
    .double_equal = true,
    .empty_in = true,
    .chained_comparisons = true,
    .is_power = 40,
    .relational_power = 45,
    .membership_power = 40,
    .concat_power = 80,
    .complement_power = 90
};
} // namespace detail

/// Parse a single SQLite expression without a connection. The result owns its source.
[[nodiscard]] constexpr sql::ast::parse_result parse_expression(
    std::string_view input, sql::ast::parse_options options = {})
{
    return sql::ast::detail::parse(input, detail::expression_rules, options);
}

} // namespace refql::sqlite

#endif // REFQL_SQLITE_PARSER_H
