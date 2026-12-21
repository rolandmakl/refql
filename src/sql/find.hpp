#pragma once

#include <refql/operations.hpp>
#include "identifier.hpp"

namespace refql::sql {

// Make the input the preserved side of a LEFT JOIN. The database applies
// its key equality and collation even for repeated and differently spelled keys.
inline std::string bulk_find(table_metadata table, std::string target, std::size_t count,
                             auto parameter)
{
    std::string sql = "WITH wanted(pos, k) AS (VALUES ";
    for (std::size_t i = 0; i < count; ++i) {
        if (i)
            sql += ", ";
        sql += "(" + std::to_string(i) + ", " + parameter(i + 1) + ")";
    }
    sql += ") SELECT ";
    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        if (i)
            sql += ", ";
        sql += "t." + quote_identifier(table.columns[i].name);
    }
    sql += " FROM wanted LEFT JOIN " + target + " AS t ON t.";
    sql += quote_identifier(table.columns[table.key_index].name);
    return sql + " = wanted.k ORDER BY wanted.pos";
}

template<class Writer, class Reader>
result<void> read_matches(auto& handle, bulk_find_request<Writer, Reader> request)
{
    auto read = [&](const Reader& row) -> result<void> {
        // The selected primary key is required on every actual match.
        auto missing = row.is_null(static_cast<int>(request.table.key_index));
        if (!missing)
            return std::unexpected(std::move(missing.error()));
        const lookup_row<Reader> match{*missing ? nullptr : &row};
        return request.read(match);
    };
    return execute_select(handle, {{}, request.write, read});
}

} // namespace refql::sql
