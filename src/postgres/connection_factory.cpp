#include <variant>
#include "state.hpp"

namespace refql::postgres {

struct detail::opening_config
{
    struct raw_options { std::string conninfo, schema; };
    std::variant<raw_options, open_options> options;
};

connection_factory::connection_factory(std::string_view conninfo, std::string_view schema)
    : config_(std::make_shared<detail::opening_config>(
        detail::opening_config::raw_options{std::string(conninfo), std::string(schema)})) {}

connection_factory::connection_factory(open_options options)
    : config_(std::make_shared<detail::opening_config>(std::move(options))) {}

result<connection> connection_factory::open() const
{
    if (!config_)
        return detail::failure("open", "empty connection factory");
    const auto* raw = std::get_if<detail::opening_config::raw_options>(&config_->options);
    auto db = raw ? connection::open(raw->conninfo, raw->schema)
                  : connection::open(std::get<open_options>(config_->options));
    if (db)
        detail::session::state(*db)->config = config_;
    return db;
}

result<connection_factory> connection::factory() const
{
    if (!handle())
        return detail::failure("factory", "closed connection");
    if (!state_->config)
        return detail::failure("factory", "opening options were not retained, use an explicit connection factory");
    return connection_factory(state_->config);
}

result<connection> connection::reopen() const
{
    return factory().and_then([](const connection_factory& factory) { return factory.open(); });
}

std::pair<long, std::size_t> session_resources(const connection& db) noexcept
{
    const auto& state = detail::session::state(db);
    if (!state || !state->db)
        return {-1, 0};
    return {state.use_count(), state->prepared};
}

session_status inspect_session(const connection& db) noexcept
{
    const auto& state = detail::session::state(db);
    auto* handle = db.handle();
    if (!handle)
        return session_status::closed;
    if (state->busy)
        return session_status::busy;
    if (PQstatus(handle) != CONNECTION_OK)
        return session_status::broken;
    if (PQpipelineStatus(handle) != PQ_PIPELINE_OFF || PQisnonblocking(handle))
        return session_status::busy;
    switch (PQtransactionStatus(handle)) {
    case PQTRANS_ACTIVE: return session_status::busy;
    case PQTRANS_INERROR: return session_status::failed_transaction;
    case PQTRANS_INTRANS: return session_status::in_transaction;
    case PQTRANS_UNKNOWN: return session_status::broken;
    case PQTRANS_IDLE: break;
    }
    if (state->pending_rollback || state->marks.pending || !state->pending_close.empty())
        return session_status::pending_cleanup;
    if (state->guard || !state->marks.stack.empty())
        return session_status::in_transaction;
    if (state->notice_registered)
        return session_status::callback_registered;
    if (state.use_count() > 1 || state->prepared)
        return session_status::outstanding_resource;
    return session_status::idle;
}

bool attach_pool_slot(connection& db, const std::shared_ptr<void>& slot) noexcept
{
    if (!db.state_ || db.state_->pool_slot)
        return false;
    db.state_->pool_slot = slot;
    return true;
}

result<void> pool_reset(connection& db)
{
    if (!pool_reusable(db))
        return detail::failure("pool_reset", "session is not idle");
    auto status = db.execute("DISCARD ALL");
    if (!status)
        return refql::unexpected(std::move(status.error()));
    // DISCARD restores the startup encoding, which may differ from the driver's.
    if (PQsetClientEncoding(db.handle(), "UTF8") != 0)
        return detail::native_error(db.handle(), nullptr, "pool_reset");
    return {};
}

result<void> pool_validate(connection& db)
{
    if (!pool_reusable(db))
        return detail::failure("pool_validate", "session is not idle");
    auto probe = db.execute("SELECT 1");
    if (!probe)
        return refql::unexpected(std::move(probe.error()));
    return {};
}

} // namespace refql::postgres
