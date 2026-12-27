#ifndef REFQL_POSTGRES_INSPECT_H
#define REFQL_POSTGRES_INSPECT_H

#include <refql/postgres/schema.hpp>

namespace refql::postgres::detail {

template<class T>
result<std::vector<T>> catalog_rows(connection& db, const parameter_list& params, std::string_view sql)
{
    auto rows = db.execute(sql, params);
    if (!rows)
        return refql::unexpected(std::move(rows.error()));
    refql::detail::record_decoder<T> decoder;
    std::vector<T> values;
    const int count = rows->row_count();
    values.reserve(count);
    for (int i = 0; i < count; ++i) {
        auto value = decoder.decode(*rows->row(i));
        if (!value)
            return refql::unexpected(std::move(value.error()));
        values.push_back(std::move(*value));
    }
    return values;
}

template<class T>
result<std::vector<T>> inspect(connection& db, const parameter_list& params, std::string_view query)
{
    std::string sql = R"(WITH tab AS (
        SELECT t.oid, t.relkind FROM pg_catalog.pg_class t
        JOIN pg_catalog.pg_namespace n ON n.oid = t.relnamespace
        WHERE n.nspname::text = $2 AND t.relname::text = $1)
    )";
    sql += query;
    return catalog_rows<T>(db, params, sql);
}

template<class T>
result<std::vector<T>> inspect(connection& db, std::string_view query, std::string_view name)
{
    parameter_list params;
    if (auto bound = bind_value(params, 1, std::string(name)); !bound)
        return refql::unexpected(std::move(bound.error()));
    if (auto bound = bind_value(params, 2, std::string(db.schema())); !bound)
        return refql::unexpected(std::move(bound.error()));
    return inspect<T>(db, params, query);
}

} // namespace refql::postgres::detail

#endif // REFQL_POSTGRES_INSPECT_H
