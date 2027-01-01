#ifndef REFQL_SQL_AST_INSPECTION_H
#define REFQL_SQL_AST_INSPECTION_H

#include <refql/error.hpp>
#include <refql/metadata.hpp>
#include <refql/sql/ast/diagnostic.hpp>

namespace refql::sql::ast {

enum class context { standalone, column_default, generated_column, check_constraint, index_expression, index_predicate };

struct schema_expression
{
    std::string column;
    ast::context context;
    parse_result expression;
    generation_storage storage = generation_storage::stored; // Only meaningful for generated columns.
};

} // namespace refql::sql::ast

namespace refql {

/// Inspect defaults and generated expressions in column order. An unsupported
/// expression has its own diagnostic and does not hide the other definitions.
template<class DB>
[[nodiscard]] result<std::vector<sql::ast::schema_expression>> inspect_expressions(
    DB& db, std::string_view table, sql::ast::parse_options options = {})
{
    if (table.empty() || table.find('\0') != table.npos)
        return unexpected(error{-1, -1, "invalid table name", "inspect expressions"});
    return execute_inspect_expressions(db, table, options);
}

} // namespace refql

#endif // REFQL_SQL_AST_INSPECTION_H
