#ifndef REFQL_SQLITE_TABLE_DEFINITION_H
#define REFQL_SQLITE_TABLE_DEFINITION_H

#include <refql/sql/ast/statement.hpp>

namespace refql::sqlite {

using table_definition = sql::ast::create_table<std::string_view>;

} // namespace refql::sqlite

#endif // REFQL_SQLITE_TABLE_DEFINITION_H
