#ifndef REFQL_SQL_CONTAINS_H
#define REFQL_SQL_CONTAINS_H

#include <algorithm>
#include <ranges>

namespace refql::sql {

constexpr bool contains(const auto& range, const auto& value)
{
    return std::ranges::find(range, value) != std::ranges::end(range);
}

} // namespace refql::sql

#endif // REFQL_SQL_CONTAINS_H
