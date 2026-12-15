#pragma once

// A minimal test backend for bounded integer ranges, compiled without reflection.
#include <cstdint>
#include <vector>
#include <refql/operations.hpp>

namespace numbers {

struct connection
{
    std::vector<std::int64_t> data;
    bool projected = false;
};
struct writer { std::vector<std::int64_t> values; };
struct reader { std::int64_t value; };

refql::result<void> bind_value(writer&, int, std::int64_t);
refql::result<void> execute_select(connection&, refql::select_request<writer, reader>);

} // namespace numbers
