#ifndef REFQL_SQLITE_CONFIGURATION_H
#define REFQL_SQLITE_CONFIGURATION_H

#include <refql/sqlite/connection.hpp>

namespace refql::sqlite {

enum class journal_mode { delete_file, truncate, persist, memory, wal, off };
enum class synchronous { off, normal, full, extra };
enum class temp_store { default_store, file, memory };
enum class checkpoint_mode { passive, full, restart, truncate };

struct checkpoint_result
{
    int log_frames;
    int checkpointed_frames;
};

[[nodiscard]] result<journal_mode> get_journal_mode(connection&);
[[nodiscard]] result<void> set_journal_mode(connection&, journal_mode);
[[nodiscard]] result<synchronous> get_synchronous(connection&);
[[nodiscard]] result<void> set_synchronous(connection&, synchronous);
[[nodiscard]] result<temp_store> get_temp_store(connection&);
[[nodiscard]] result<void> set_temp_store(connection&, temp_store);
[[nodiscard]] result<int> get_cache_size(connection&);
[[nodiscard]] result<void> set_cache_size(connection&, int pages_or_negative_kib);
[[nodiscard]] result<std::chrono::milliseconds> get_busy_timeout(connection&);
[[nodiscard]] result<void> set_busy_timeout(connection&, std::chrono::milliseconds);
[[nodiscard]] result<int> get_wal_autocheckpoint(connection&);
[[nodiscard]] result<void> set_wal_autocheckpoint(connection&, int pages);
[[nodiscard]] result<checkpoint_result> checkpoint(connection&, checkpoint_mode = checkpoint_mode::passive);

} // namespace refql::sqlite

#endif // REFQL_SQLITE_CONFIGURATION_H
