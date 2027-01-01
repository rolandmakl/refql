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

inline std::string negative_integer(std::string_view digits)
{
    bool wide = digits.size() > 10 || (digits.size() == 10 && digits > "2147483648");
    return "'-" + std::string(digits) + (wide ? "'::bigint" : "'::integer");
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
    auto canonical = parse_expression(negative_integer(digits));
    return canonical && *canonical == observed;
}

// Match the spelling pg_get_expr uses for constants inside a predicate
// or key. Rewrite only reflected literal leaves, never catalog casts on
// columns, functions or compound expressions.
inline std::optional<sql::ast::parse_result> catalog_literals(sql::ast::tree_view tree)
{
    namespace ast = sql::ast;
    std::string sql;
    std::size_t offset = 0;
    for (auto& node : tree.nodes()) {
        auto number = std::get_if<ast::unary>(&node.value);
        auto text = std::get_if<ast::literal>(&node.value);
        std::string spelling;
        if (text && text->kind == ast::literal_kind::text)
            spelling = std::string(tree.text(text->value)) + "::text";
        else if (number && number->operation == ast::unary_operator::negative) {
            auto value = std::get_if<ast::literal>(&tree.node(number->operand).value);
            if (!value || value->kind != ast::literal_kind::integer) continue;
            spelling = negative_integer(tree.text(value->value));
        } else continue;
        if (node.source.offset < offset) return {};
        sql += tree.source().substr(offset, node.source.offset - offset);
        sql += spelling;
        offset = node.source.offset + node.source.length;
    }
    if (!offset) return {};
    sql += tree.source().substr(offset);
    return parse_expression(sql);
}

inline constexpr sql::column_rules<table_definition> column_expressions{
    resolve_expression, render_column, parse_expression, equivalent_default, catalog_literals, true
};

} // namespace refql::postgres::detail

#endif // REFQL_POSTGRES_COLUMN_EXPRESSION_H
