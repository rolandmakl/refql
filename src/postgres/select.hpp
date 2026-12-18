#pragma once

#include <refql/postgres/operations.hpp>
#include "identifier.hpp"

namespace refql::postgres::detail {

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

inline result<void> read_all(const result_buffer& rows, operation_callback<const row_view> read)
{
    for (int i = 0; i < rows.row_count(); ++i) {
        auto row = rows.row(i);
        if (auto status = read(*row); !status)
            return status;
    }
    return {};
}

} // namespace refql::postgres::detail
