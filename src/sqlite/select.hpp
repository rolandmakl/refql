#pragma once

#include <refql/sqlite/operations.hpp>

namespace refql::sqlite::detail {

struct statement_reader
{
    static result<void> read_all(statement& stmt, operation_callback<const row_view> read);
};

} // namespace refql::sqlite::detail
