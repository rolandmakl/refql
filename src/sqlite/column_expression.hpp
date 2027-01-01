#ifndef REFQL_SQLITE_COLUMN_EXPRESSION_H
#define REFQL_SQLITE_COLUMN_EXPRESSION_H

#include <refql/sqlite/parser.hpp>
#include "../sql/column_expression.hpp"

namespace refql::sqlite::detail {

inline result<std::string> render_column(const sql::ast::resolved_tree& tree,
                                         const sql::ast::column_expression& entry)
{
    if (entry.epoch_seconds) return std::string("unixepoch()");
    return render_expression(tree);
}

inline constexpr sql::column_rules<table_definition> column_expressions{
    resolve_expression, render_column, parse_expression
};

} // namespace refql::sqlite::detail

#endif // REFQL_SQLITE_COLUMN_EXPRESSION_H
