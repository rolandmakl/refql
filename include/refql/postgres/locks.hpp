#ifndef REFQL_POSTGRES_LOCKS_H
#define REFQL_POSTGRES_LOCKS_H

#include <refql/postgres/connection.hpp>
#include <variant>

namespace refql::postgres {

struct lock_pair { std::int32_t first, second; };
using advisory_key = std::variant<std::int64_t, lock_pair>;
enum class lock_scope { transaction, session };
enum class lock_mode { exclusive, shared };

[[nodiscard]] result<void> advisory_lock(connection&, advisory_key, lock_scope = lock_scope::transaction,
                                          lock_mode = lock_mode::exclusive);
[[nodiscard]] result<bool> try_advisory_lock(connection&, advisory_key, lock_scope = lock_scope::transaction,
                                              lock_mode = lock_mode::exclusive);
/// Release one session-level acquisition. Transaction locks end with their transaction.
[[nodiscard]] result<bool> advisory_unlock(connection&, advisory_key, lock_mode = lock_mode::exclusive);

} // namespace refql::postgres

#endif // REFQL_POSTGRES_LOCKS_H
