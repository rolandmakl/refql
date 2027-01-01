#ifndef REFQL_TEST_RANGE_H
#define REFQL_TEST_RANGE_H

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
struct prepared_range { connection snapshot; };
struct prepared_merge { bool partial{}; };
struct writer { std::vector<std::int64_t> values; };
struct reader { std::int64_t value; };

refql::result<void> bind_value(writer&, int, std::int64_t);
refql::result<prepared_merge> prepare_insert_handle(connection&, refql::insert_description);
refql::result<std::int64_t> execute_mutation(prepared_merge&, refql::mutation_request<writer>);
refql::result<prepared_range> prepare_select_handle(connection&, refql::select_description);
refql::result<void> execute_select(prepared_range&, refql::select_request<writer, reader>);
refql::result<std::int64_t> execute_mutation(connection&, refql::mutation_request<writer>);
refql::result<void> execute_select(connection&, refql::select_request<writer, reader>);

} // namespace numbers

#endif // REFQL_TEST_RANGE_H
