#ifndef REFQL_SQLITE_TABLE_DEFINITION_H
#define REFQL_SQLITE_TABLE_DEFINITION_H

#include <refql/metadata.hpp>

namespace refql::sqlite {

struct table_definition : table_metadata
{
    std::span<const std::string_view> types;
};

} // namespace refql::sqlite

#endif // REFQL_SQLITE_TABLE_DEFINITION_H
