#ifndef REFQL_POSTGRES_AGGREGATE_H
#define REFQL_POSTGRES_AGGREGATE_H

#include <string>
#include <refql/query/description.hpp>
#include "../sql/builder.hpp"

namespace refql::postgres::detail {

std::string_view append_aggregate(sql::builder&, std::span<const source_description>, projection_term,
                                  std::string_view input, std::string_view filter);

} // namespace refql::postgres::detail

#endif // REFQL_POSTGRES_AGGREGATE_H
