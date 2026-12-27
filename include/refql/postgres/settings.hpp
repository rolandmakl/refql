#ifndef REFQL_POSTGRES_SETTINGS_H
#define REFQL_POSTGRES_SETTINGS_H

#include <refql/postgres/connection.hpp>

namespace refql::postgres {

enum class setting_scope { session, transaction };

[[nodiscard]] result<void> set_statement_timeout(connection&, std::chrono::milliseconds, setting_scope = setting_scope::session);
[[nodiscard]] result<void> set_lock_timeout(connection&, std::chrono::milliseconds, setting_scope = setting_scope::session);
[[nodiscard]] result<void> set_idle_transaction_timeout(connection&, std::chrono::milliseconds, setting_scope = setting_scope::session);
[[nodiscard]] result<void> set_application_name(connection&, std::string_view, setting_scope = setting_scope::session);

[[nodiscard]] result<std::chrono::milliseconds> get_statement_timeout(connection&);
[[nodiscard]] result<std::chrono::milliseconds> get_lock_timeout(connection&);
[[nodiscard]] result<std::chrono::milliseconds> get_idle_transaction_timeout(connection&);
[[nodiscard]] result<std::string> get_application_name(connection&);

} // namespace refql::postgres

#endif // REFQL_POSTGRES_SETTINGS_H
