#pragma once

#include <refql/error.hpp>
#include <refql/query/description.hpp>

struct sqlite3;

namespace refql::sqlite::detail {

result<void> register_aggregate_check(sqlite3* db);
bool valid_projection(projection_term term);
std::string aggregate_sql(projection_term term, const std::string& column);

} // namespace refql::sqlite::detail
