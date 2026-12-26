#ifndef REFQL_TEST_SEQUENCE_H
#define REFQL_TEST_SEQUENCE_H

// A streaming-only backend. Each call computes one integer without storing
// the sequence. Counters let the caller check exactly when the cursor advances.
#include <cstdint>
#include <memory>
#include <optional>

#include <refql/operations.hpp>

namespace sequence {

struct counters
{
    int reads = 0;
    int closes = 0;
    int fail_on = 0;
    bool fail_close = false;
};

struct connection
{
    std::shared_ptr<counters> stats = std::make_shared<counters>();
};

struct writer { std::int64_t limit = 0; };
struct reader { std::int64_t value; };
struct cursor
{
    std::shared_ptr<counters> stats;
    std::int64_t limit;
    std::int64_t position = 0;
};

refql::result<void> bind_value(writer&, int, std::int64_t);
refql::result<cursor> open_select(connection&, refql::open_select_request<writer>);
refql::result<std::optional<reader>> next_row(cursor&);
refql::result<void> close_cursor(cursor&);

} // namespace sequence

#endif // REFQL_TEST_SEQUENCE_H
