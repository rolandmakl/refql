#pragma once

#include <refql/sqlite/operations.hpp>

namespace refql::sqlite::detail {

std::string target(table_metadata table);
std::string select_sql(table_metadata table, std::span<const projection_term> fields = {});
result<void> read_all(statement& stmt, operation_callback<const row_view> read);

} // namespace refql::sqlite::detail
