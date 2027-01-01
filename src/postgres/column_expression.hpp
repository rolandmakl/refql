#ifndef REFQL_POSTGRES_COLUMN_EXPRESSION_H
#define REFQL_POSTGRES_COLUMN_EXPRESSION_H

#include <refql/postgres/parser.hpp>
#include "../sql/column_expression.hpp"

namespace refql::postgres::detail {

inline result<std::string> render_column(const sql::ast::resolved_tree& tree,
                                         const sql::ast::column_expression& entry)
{
    namespace ast = sql::ast;
    if (entry.storage != generation_storage::stored)
        return unexpected(error{-1, -1, "PostgreSQL 17 requires STORED generation", "create table"});
    if (entry.epoch_seconds) return std::string("date_trunc('second'::text, CURRENT_TIMESTAMP)");
    auto sql = render_expression(tree);
    if (!sql || tree.context() != ast::context::column_default) return sql;
    const auto& root = entry.expression.node(entry.expression.root()).value;
    if (std::holds_alternative<ast::special>(root))
        return "(" + *sql + ")::text";
    if (auto literal = std::get_if<ast::literal>(&root); literal && literal->kind == ast::literal_kind::text)
        return *sql + "::text";
    return sql;
}

// pg_get_expr prints negative integer constants as quoted values cast to
// the inferred integer width. Never strip arbitrary casts from a formula.
inline bool equivalent_default(sql::ast::tree_view expected, sql::ast::tree_view observed)
{
    namespace ast = sql::ast;
    if (expected.size() != 2) return false;
    auto sign = std::get_if<ast::unary>(&expected.node(expected.root()).value);
    auto number = std::get_if<ast::literal>(&expected.node(ast::id{0}).value);
    if (!sign || sign->operation != ast::unary_operator::negative ||
        !number || number->kind != ast::literal_kind::integer) return false;
    auto digits = expected.text(number->value);
    bool wide = digits.size() > 10 || (digits.size() == 10 && digits > "2147483648");
    auto canonical = parse_expression("'-" + std::string(digits) + (wide ? "'::bigint" : "'::integer"));
    return canonical && *canonical == observed;
}

inline constexpr sql::column_rules<table_definition> column_expressions{
    resolve_expression, render_column, parse_expression, equivalent_default
};

} // namespace refql::postgres::detail

#endif // REFQL_POSTGRES_COLUMN_EXPRESSION_H
