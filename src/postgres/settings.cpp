#include <refql/postgres/settings.hpp>
#include <refql/postgres/codec.hpp>
#include "state.hpp"

namespace refql::postgres {

namespace {

bool valid_text(std::string_view s)
{
    return s.find('\0') == s.npos;
}

result<std::string> attribute(const connection& db, const char* name, auto read)
{
    if (!db.handle())
        return detail::failure(name, "connection closed");
    const char* value = read(db.handle());
    if (!value)
        return detail::failure(name, "attribute unavailable");
    return std::string(value);
}

result<void> set(connection& db, const char* name, std::string value, setting_scope scope)
{
    if (scope != setting_scope::session && scope != setting_scope::transaction)
        return detail::failure(name, "invalid setting scope");
    if (scope == setting_scope::transaction && db.transaction_status() != transaction_state::in_transaction)
        return detail::failure(name, "transaction-local setting requires an active transaction");
    parameter_list params;
    if (auto bound = bind_value(params, 1, std::string(name)); !bound)
        return bound;
    if (auto bound = bind_value(params, 2, value); !bound)
        return bound;
    if (auto bound = bind_value(params, 3, scope == setting_scope::transaction); !bound)
        return bound;
    auto rows = db.execute("SELECT pg_catalog.set_config($1, $2, $3)", params);
    if (!rows)
        return refql::unexpected(rows.error());
    return {};
}

using milliseconds = std::chrono::milliseconds;

result<void> set_timeout(connection& db, const char* name, milliseconds timeout, setting_scope scope)
{
    if (timeout.count() < 0 || !std::in_range<int>(timeout.count()))
        return detail::failure(name, "timeout outside PostgreSQL millisecond range");
    return set(db, name, std::to_string(timeout.count()) + "ms", scope);
}

result<milliseconds> get_timeout(connection& db, const char* name)
{
    // pg_settings reports these three settings in ms regardless of SHOW formatting.
    parameter_list params;
    if (auto bound = bind_value(params, 1, std::string(name)); !bound)
        return refql::unexpected(bound.error());
    auto rows = db.execute("SELECT setting::bigint FROM pg_catalog.pg_settings WHERE name = $1 AND unit = 'ms'", params);
    if (!rows)
        return refql::unexpected(rows.error());
    if (rows->row_count() != 1)
        return detail::failure(name, "timeout unavailable");
    auto value = read_value<std::int64_t>(*rows->row(0), 0);
    if (!value)
        return refql::unexpected(value.error());
    return milliseconds(*value);
}

} // namespace

result<connection> connection::open(const open_options& options)
{
    if (options.port && (*options.port <= 0 || *options.port > 65535))
        return detail::failure("open", "port outside [1, 65535]");
    if (options.connect_timeout.count() < 0 || !std::in_range<int>(options.connect_timeout.count()))
        return detail::failure("open", "invalid connection timeout");
    if (options.application_name.size() > 63)
        return detail::failure("open", "application name exceeds 63 bytes");
    if (!valid_text(options.host) || !valid_text(options.database) || !valid_text(options.user)
        || !valid_text(options.application_name) || !valid_text(options.password))
        return detail::failure("open", "embedded NUL in connection options");
    auto port = options.port ? std::to_string(*options.port) : std::string{};
    auto timeout = options.connect_timeout.count() ? std::to_string(options.connect_timeout.count()) : std::string{};
    const char* keys[] = {"host", "port", "dbname", "user", "application_name", "connect_timeout", "password", nullptr};
    const char* values[] = {options.host.c_str(), port.c_str(), options.database.c_str(), options.user.c_str(),
                            options.application_name.c_str(), timeout.c_str(), options.password.c_str(), nullptr};
    auto state = std::make_shared<detail::connection_state>();
    if (auto status = state->configure_schema(options.schema); !status)
        return refql::unexpected(status.error());
    // Do not expand a database name as a second connection string.
    state->db.reset(PQconnectdbParams(keys, values, 0));
    return initialize(std::move(state));
}

result<int> connection::server_version() const
{
    if (!handle())
        return detail::failure("server_version", "connection closed");
    return PQserverVersion(handle());
}

result<std::string> connection::host() const { return attribute(*this, "host", PQhost); }
result<std::string> connection::port() const { return attribute(*this, "port", PQport); }
result<std::string> connection::database() const { return attribute(*this, "database", PQdb); }
result<std::string> connection::user() const { return attribute(*this, "user", PQuser); }

result<int> connection::backend_pid() const
{
    if (!handle())
        return detail::failure("backend_pid", "connection closed");
    return PQbackendPID(handle());
}

result<bool> connection::ssl_in_use() const
{
    if (!handle())
        return detail::failure("ssl_in_use", "connection closed");
    return PQsslInUse(handle()) != 0;
}

result<transaction_state> connection::transaction_status() const
{
    if (!handle())
        return detail::failure("transaction_status", "connection closed");
    switch (PQtransactionStatus(handle())) {
    case PQTRANS_IDLE: return transaction_state::idle;
    case PQTRANS_ACTIVE: return transaction_state::active;
    case PQTRANS_INTRANS: return transaction_state::in_transaction;
    case PQTRANS_INERROR: return transaction_state::failed;
    default: return transaction_state::unknown;
    }
}

result<void> set_statement_timeout(connection& db, milliseconds value, setting_scope scope)
{
    return set_timeout(db, "statement_timeout", value, scope);
}

result<void> set_lock_timeout(connection& db, milliseconds value, setting_scope scope)
{
    return set_timeout(db, "lock_timeout", value, scope);
}

result<void> set_idle_transaction_timeout(connection& db, milliseconds value, setting_scope scope)
{
    return set_timeout(db, "idle_in_transaction_session_timeout", value, scope);
}

result<void> set_application_name(connection& db, std::string_view name, setting_scope scope)
{
    if (name.size() > 63 || !valid_text(name))
        return detail::failure("application_name", "invalid application name");
    return set(db, "application_name", std::string(name), scope);
}

result<milliseconds> get_statement_timeout(connection& db) { return get_timeout(db, "statement_timeout"); }
result<milliseconds> get_lock_timeout(connection& db) { return get_timeout(db, "lock_timeout"); }
result<milliseconds> get_idle_transaction_timeout(connection& db)
{
    return get_timeout(db, "idle_in_transaction_session_timeout");
}

result<std::string> get_application_name(connection& db)
{
    auto rows = db.execute("SELECT pg_catalog.current_setting('application_name')");
    if (!rows)
        return refql::unexpected(rows.error());
    if (rows->row_count() != 1)
        return detail::failure("application_name", "setting unavailable");
    return read_value<std::string>(*rows->row(0), 0);
}

} // namespace refql::postgres
