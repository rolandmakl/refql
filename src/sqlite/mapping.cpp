#include <refql/sqlite/statement.hpp>

#include "state.hpp"

namespace refql::sqlite::detail {

result<void> check_record_parameters(const statement& stmt, std::size_t count)
{
    auto* handle = stmt.handle();
    if (!handle)
        return failure(SQLITE_MISUSE, "bind_record", "statement finalized");

    const int slots = sqlite3_bind_parameter_count(handle);
    if (!std::cmp_equal(slots, count))
        return failure(SQLITE_RANGE, "bind_record", "parameter count differs from field count");

    // SQLite counts up to the largest ?NNN slot, including unused holes.
    for (int i = 1; i <= slots; ++i) {
        if (sqlite3_bind_parameter_name(handle, i))
            return failure(SQLITE_MISUSE, "bind_record", "expected anonymous ? parameters");
    }
    return {};
}

refql::unexpected<error> projection_error(const std::string& message)
{
    return failure(SQLITE_MISMATCH, "read_record", message.c_str());
}

} // namespace refql::sqlite::detail
