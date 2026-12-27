#ifndef REFQL_SQLITE_INSPECT_H
#define REFQL_SQLITE_INSPECT_H

#include <refql/sqlite/schema.hpp>

namespace refql::sqlite::detail {

// Use the same checked, owning record decoder as application queries. Every
// inspection query binds the table name as data, including names with quotes.
template<mappable_record T>
result<std::vector<T>> inspect(connection& db, std::string_view sql, std::string_view table)
{
    auto stmt = db.prepare(sql);
    if (!stmt)
        return refql::unexpected(std::move(stmt.error()));
    if (auto bound = stmt->bind(1, table); !bound)
        return refql::unexpected(std::move(bound.error()));

    refql::detail::record_decoder<T> decoder;
    std::vector<T> rows;
    for (;;) {
        auto row = stmt->step();
        if (!row)
            return refql::unexpected(std::move(row.error()));
        if (!row->has_value())
            return rows;
        auto decoded = decoder.decode(**row);
        if (!decoded)
            return refql::unexpected(std::move(decoded.error()));
        rows.push_back(std::move(*decoded));
    }
}

// SQLite applies the affinity tests in this order, e.g. FLOATING POINT
// has INTEGER affinity because the type contains INT.
inline std::string_view affinity(std::string_view type)
{
    if (type.contains("INT"))
        return "INTEGER";
    if (type.contains("CHAR") || type.contains("CLOB") || type.contains("TEXT"))
        return "TEXT";
    if (type.empty() || type.contains("BLOB"))
        return "BLOB";
    if (type.contains("REAL") || type.contains("FLOA") || type.contains("DOUB"))
        return "REAL";
    return "NUMERIC";
}

} // namespace refql::sqlite::detail

#endif // REFQL_SQLITE_INSPECT_H
