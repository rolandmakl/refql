#ifndef REFQL_SQLITE_AGGREGATE_H
#define REFQL_SQLITE_AGGREGATE_H

#include <refql/error.hpp>
#include <refql/query/description.hpp>
#include "../sql/builder.hpp"

struct sqlite3;

namespace refql::sqlite::detail {

result<void> register_aggregate_check(sqlite3* db);
std::string_view append_aggregate(sql::builder&, std::span<const source_description>, projection_term);

} // namespace refql::sqlite::detail

#endif // REFQL_SQLITE_AGGREGATE_H
