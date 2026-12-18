#pragma once

#include <string>
#include <refql/query/description.hpp>

namespace refql::postgres::detail {

std::string aggregate_sql(projection_term term, const std::string& column);

} // namespace refql::postgres::detail
