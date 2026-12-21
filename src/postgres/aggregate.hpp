#pragma once

#include <string>
#include <refql/query/description.hpp>
#include "../sql/builder.hpp"

namespace refql::postgres::detail {

void append_aggregate(sql::builder&, std::span<const source_description>, projection_term);

} // namespace refql::postgres::detail
