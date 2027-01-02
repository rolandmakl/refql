#ifndef REFQL_SQL_FIND_H
#define REFQL_SQL_FIND_H

#include <refql/operations.hpp>
#include "identifier.hpp"

#include "document.hpp"

namespace refql::sql {

// Make the input the preserved side of a LEFT JOIN. The database applies
// its key equality and collation even for repeated and differently spelled keys.
inline builder begin_bulk_find(const ast::record_statement& statement, char prefix, auto cast,
                               std::size_t extra = 0)
{
    const auto& table = statement.table;
    auto count = statement.count;
    builder sql(144 + extra + table.columns.size() * 20 + count * 24 * table.key().size());
    sql.append("WITH wanted(pos");
    for (std::size_t j = 0; j < table.key().size(); ++j) {
        sql.append(", k");
        if (j) sql.number(j);
    }
    sql.append(") AS (VALUES ");
    std::size_t slot = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (i)
            sql.append(", ");
        sql.append("(").number(i);
        for (auto index : table.key()) {
            sql.append(", ").parameter(prefix, ++slot);
            std::string_view type;
            if constexpr (requires { cast(index); })
                type = cast(index);
            else
                type = cast;
            if (!type.empty())
                sql.append("::").append(type);
        }
        sql.append(")");
    }
    sql.append(") SELECT ");
    for (std::size_t i = 0; i < table.columns.size(); ++i) {
        if (i)
            sql.append(", ");
        document_output(sql, prefix, table.columns[i].document, [&] { sql.append("t.").identifier(table.columns[i].name); });
        if (prefix == '?' && table.columns[i].document != document_storage::none)
            sql.append(" AS ").identifier(table.columns[i].name);
    }
    sql.append(" FROM wanted LEFT JOIN ");
    return sql;
}

inline void match_wanted(builder& sql, table_metadata table, std::string_view alias)
{
    std::size_t j = 0;
    for (auto i : table.key()) {
        if (j)
            sql.append(" AND ");
        sql.append(alias).identifier(table.columns[i].name).append(" = wanted.k");
        if (j) sql.number(j);
        ++j;
    }
}

struct untyped_key
{
    std::string_view operator()(std::size_t) const { return {}; }
};

template<class Cast = untyped_key>
std::string bulk_find(const ast::record_statement& statement, std::string_view schema, char prefix, Cast cast = {})
{
    const auto& table = statement.table;
    auto sql = begin_bulk_find(statement, prefix, cast);
    sql.append(schema).identifier(table.name).append(" AS t ON ");
    match_wanted(sql, table, "t.");
    sql.append(" ORDER BY wanted.pos");
    return std::move(sql).finish();
}

template<class Writer, class Reader>
result<void> with_matches(bulk_find_request<Writer, Reader> request, auto consume)
{
    auto read = [&](const Reader& row) -> result<void> {
        // The selected primary key is required on every actual match.
        auto missing = row.is_null(static_cast<int>(request.table.key_index));
        if (!missing)
            return refql::unexpected(std::move(missing.error()));
        const lookup_row<Reader> match{*missing ? nullptr : &row};
        return request.read(match);
    };
    return consume(read);
}

template<class Writer, class Reader>
result<void> read_matches(auto& handle, bulk_find_request<Writer, Reader> request)
{
    return with_matches(request, [&](auto& read) { return execute_select(handle, {{}, request.write, read}); });
}

} // namespace refql::sql

#endif // REFQL_SQL_FIND_H
