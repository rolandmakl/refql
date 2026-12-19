#pragma once

#include <refql/postgres/operations.hpp>
#include "identifier.hpp"

namespace refql::postgres::detail {

result<std::string> select_statement(select_description query, parameter_list& params);

inline std::string select_sql(table_metadata table)
{
    std::string sql;
    for (const auto& column : table.columns) {
        if (!sql.empty())
            sql += ", ";
        sql += "t." + quote_identifier(column.name);
    }
    return "SELECT " + sql + " FROM " + target(table) + " AS t";
}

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
