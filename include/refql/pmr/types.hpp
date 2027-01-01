#ifndef REFQL_PMR_TYPES_H
#define REFQL_PMR_TYPES_H

#include <cstddef>
#include <memory_resource>
#include <string>
#include <vector>

namespace refql::pmr {

using std::pmr::polymorphic_allocator;
using std::pmr::string;
using std::pmr::vector;
using bytes = vector<std::byte>;

} // namespace refql::pmr

#endif // REFQL_PMR_TYPES_H
