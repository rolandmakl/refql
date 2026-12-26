#ifndef REFQL_TEST_MEMORY_H
#define REFQL_TEST_MEMORY_H

// A test double for one text field and a generated key. This header and its
// implementation can compile independently of SQLite and the user's entity.
#include <refql/operations.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace memory {

struct connection { std::vector<std::string> values; };
struct writer { std::string text; };
struct reader { std::int64_t key; const std::string& text; };

refql::result<void> bind_value(writer&, int, const std::string&);
refql::result<void> execute_insert(connection&, refql::insert_request<writer, reader>);
refql::result<void> execute_list(connection&, refql::list_request<reader>);

} // namespace memory

#endif // REFQL_TEST_MEMORY_H
