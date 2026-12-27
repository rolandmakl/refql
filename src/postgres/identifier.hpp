#ifndef REFQL_POSTGRES_IDENTIFIER_H
#define REFQL_POSTGRES_IDENTIFIER_H

#include <exception>
#include <refql/postgres/codec.hpp>
#include "../sql/identifier.hpp"

namespace refql::postgres::detail {

using sql::action_sql;
using sql::quote_identifier;

inline bool valid_identifier(std::string_view name)
{
    return !name.empty() && name.size() <= 63 && name.find('\0') == name.npos;
}

inline std::string target(table_metadata table, std::string_view prefix)
{
    return std::string(prefix) + quote_identifier(table.name);
}

constexpr std::string_view type_name(data_type type)
{
    switch (type) {
    case data_type::boolean:          return "BOOLEAN";
    case data_type::bytea:            return "BYTEA";
    case data_type::bigint:           return "BIGINT";
    case data_type::smallint:         return "SMALLINT";
    case data_type::integer:          return "INTEGER";
    case data_type::text:             return "TEXT";
    case data_type::real:             return "REAL";
    case data_type::double_precision: return "DOUBLE PRECISION";
    case data_type::timestamptz:      return "TIMESTAMPTZ";
    case data_type::uuid: return "UUID";
    case data_type::json: return "JSON";
    case data_type::jsonb: return "JSONB";
    case data_type::date: return "DATE";
    case data_type::time: return "TIME";
    case data_type::timestamp: return "TIMESTAMP";
    case data_type::interval: return "INTERVAL";
    case data_type::numeric: return "NUMERIC";
    case data_type::boolean_array: return "BOOLEAN[]";
    case data_type::bytea_array: return "BYTEA[]";
    case data_type::smallint_array: return "SMALLINT[]";
    case data_type::integer_array: return "INTEGER[]";
    case data_type::text_array: return "TEXT[]";
    case data_type::bigint_array: return "BIGINT[]";
    case data_type::real_array: return "REAL[]";
    case data_type::double_precision_array: return "DOUBLE PRECISION[]";
    case data_type::timestamptz_array: return "TIMESTAMPTZ[]";
    case data_type::uuid_array: return "UUID[]";
    case data_type::json_array: return "JSON[]";
    case data_type::jsonb_array: return "JSONB[]";
    case data_type::date_array: return "DATE[]";
    case data_type::time_array: return "TIME[]";
    case data_type::timestamp_array: return "TIMESTAMP[]";
    case data_type::interval_array: return "INTERVAL[]";
    case data_type::numeric_array: return "NUMERIC[]";
    }
    std::terminate();
}

} // namespace refql::postgres::detail

#endif // REFQL_POSTGRES_IDENTIFIER_H
