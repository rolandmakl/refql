#ifndef REFQL_TEST_RUNTIME_BRIDGE_H
#define REFQL_TEST_RUNTIME_BRIDGE_H

#include <memory>
#include <refql/operations.hpp>

refql::result<std::unique_ptr<int>> visit_value(int value, refql::operation_callback<int> visit);

#endif // REFQL_TEST_RUNTIME_BRIDGE_H
