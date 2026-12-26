#ifndef REFQL_POSTGRES_IDENTIFIER_H
#define REFQL_POSTGRES_IDENTIFIER_H

#include <refql/postgres/codec.hpp>
#include "../sql/identifier.hpp"

namespace refql::postgres::detail {

using sql::action_sql;
using sql::quote_identifier;

inline std::string target(table_metadata table)
{
    return "public." + quote_identifier(table.name);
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
    }
    std::unreachable();
}

} // namespace refql::postgres::detail

#endif // REFQL_POSTGRES_IDENTIFIER_H
