#ifndef REFQL_POSTGRES_SELECT_H
#define REFQL_POSTGRES_SELECT_H

#include <refql/postgres/operations.hpp>
#include "identifier.hpp"

namespace refql::postgres::detail {

result<std::string> select_statement(sql::ast::select_statement query, parameter_list& params,
                                     std::string_view schema = "public.");

inline result<void> read_all(const result_buffer& rows, operation_callback<const row_view> read,
                             row_reservation reserve = {})
{
    const int count = rows.row_count();
    reserve(count);
    for (int i = 0; i < count; ++i) {
        auto row = rows.row(i);
        if (auto status = read(*row); !status)
            return status;
    }
    return {};
}

} // namespace refql::postgres::detail

#endif // REFQL_POSTGRES_SELECT_H
