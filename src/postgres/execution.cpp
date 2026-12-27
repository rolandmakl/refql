#include "state.hpp"

#include <refql/refql.hpp>

#include <limits>

namespace refql::postgres {

result<void> parameter_list::bind(int slot, unsigned type, std::optional<std::string> bytes)
{
    if (slot != static_cast<int>(size()) + 1 || slot > 65535 || !type) REFQL_UNLIKELY
        return detail::failure("bind", "invalid parameter slot or type");
    if (bytes && bytes->size() > std::numeric_limits<int>::max()) REFQL_UNLIKELY
        return detail::failure("bind", "parameter exceeds libpq length limit");
    values_.push_back({type, std::move(bytes)});
    return {};
}

result<result_buffer> connection::execute(std::string_view sql, const parameter_list& parameters)
{
    if (!handle() || state_->busy || sql.empty() || sql.find('\0') != sql.npos)
        return detail::failure("execute", "unavailable connection or invalid SQL");
    detail::arguments args(parameters);
    return state_->receive(PQexecParams(handle(), std::string(sql).c_str(), args.count(),
        args.types.data(), args.values.data(), args.lengths.data(), args.formats.data(), 1), "execute");
}

result<prepared_statement> connection::prepare(std::string_view sql)
{
    if (!handle() || state_->busy || sql.empty() || sql.find('\0') != sql.npos)
        return detail::failure("prepare", "unavailable connection or invalid SQL");
    state_->pending_close.reserve(state_->prepared + 1);
    auto name = "refql_" + std::to_string(++state_->serial);
    auto created = state_->receive(PQprepare(handle(), name.c_str(), std::string(sql).c_str(), 0, nullptr),
                                   "prepare");
    if (!created)
        return refql::unexpected(std::move(created.error()));

    ++state_->prepared;
    prepared_statement stmt(state_, std::move(name));
    auto info = state_->receive(PQdescribePrepared(handle(), stmt.name_.c_str()), "describe");
    if (!info)
        return refql::unexpected(std::move(info.error()));
    const int count = PQnparams(info->handle());
    stmt.types_.reserve(count);
    for (int i = 0; i < count; ++i)
        stmt.types_.push_back(PQparamtype(info->handle(), i));
    return stmt;
}

result<result_buffer> prepared_statement::execute(const parameter_list& parameters) const
{
    if (!state_ || !state_->db || state_->busy)
        return detail::failure("execute", "unavailable prepared statement");
    detail::arguments args(parameters);
    if (args.types != types_)
        return detail::failure("execute", "parameter count or binary types differ from prepared statement");
    return state_->receive(PQexecPrepared(state_->db.get(), name_.c_str(), args.count(),
        args.values.data(), args.lengths.data(), args.formats.data(), 1), "execute");
}

result<void> prepared_statement::close()
{
    if (!state_)
        return {};
    if (!state_->db || state_->busy)
        return detail::failure("close", "connection unavailable");
    auto state = std::move(state_);
    --state->prepared;
    auto closed = state->receive(PQclosePrepared(state->db.get(), name_.c_str()), "close prepared");
    if (!closed)
        return refql::unexpected(std::move(closed.error()));
    return {};
}

prepared_statement::~prepared_statement() noexcept
{
    if (state_ && state_->db) {
        if (state_->busy) {
            // Reserve a slot at preparation so cleanup cannot allocate.
            state_->pending_close.push_back(std::move(name_));
        } else {
            PQclear(PQclosePrepared(state_->db.get(), name_.c_str()));
        }
        --state_->prepared;
    }
}

PGresult* detail::connection_state::finish_busy(PGresult* error) noexcept
{
    busy = false;
    auto consume = [&](PGresult* data) {
        if (!error && data && PQresultStatus(data) != PGRES_COMMAND_OK)
            error = data;
        else
            PQclear(data);
    };
    if (std::exchange(pending_rollback, false))
        consume(PQexec(db.get(), "ROLLBACK"));
    marks.cleanup(*this);
    for (const auto& name : pending_close)
        consume(PQclosePrepared(db.get(), name.c_str()));
    pending_close.clear();
    return error;
}

result<transaction> connection::begin_transaction()
{
    return begin_transaction({});
}

result<transaction> connection::begin_transaction(transaction_options options)
{
    if (!handle() || state_->busy || state_->guard || PQtransactionStatus(handle()) != PQTRANS_IDLE)
        return detail::failure("begin", "connection unavailable or transaction already active");
    std::string sql = "BEGIN";
    switch (options.isolation) {
    case isolation_level::server_default: break;
    case isolation_level::read_committed: sql += " ISOLATION LEVEL READ COMMITTED"; break;
    case isolation_level::repeatable_read: sql += " ISOLATION LEVEL REPEATABLE READ"; break;
    case isolation_level::serializable: sql += " ISOLATION LEVEL SERIALIZABLE"; break;
    default: return detail::failure("begin", "invalid isolation level");
    }
    switch (options.access) {
    case access_mode::server_default: break;
    case access_mode::read_only: sql += " READ ONLY"; break;
    case access_mode::read_write: sql += " READ WRITE"; break;
    default: return detail::failure("begin", "invalid access mode");
    }
    if (options.deferrable.value_or(false)) {
        if (options.isolation != isolation_level::serializable || options.access != access_mode::read_only)
            return detail::failure("begin", "DEFERRABLE requires SERIALIZABLE READ ONLY");
        sql += " DEFERRABLE";
    } else if (options.deferrable.has_value()) {
        sql += " NOT DEFERRABLE";
    }
    auto begun = execute(sql);
    if (!begun)
        return refql::unexpected(std::move(begun.error()));
    state_->guard = true;
    return transaction(state_);
}

bool detail::connection_state::transaction_active() const noexcept
{
    if (!db)
        return false;
    auto status = PQtransactionStatus(db.get());
    return status == PQTRANS_INTRANS || status == PQTRANS_INERROR || status == PQTRANS_ACTIVE;
}

result<void> detail::connection_state::savepoint_command(const std::string& sql)
{
    auto result = receive(PQexec(db.get(), sql.c_str()), "savepoint");
    if (!result)
        return refql::unexpected(std::move(result.error()));
    return {};
}

bool detail::connection_state::cleanup_command(const std::string& sql) noexcept
{
    auto* response = PQexec(db.get(), sql.c_str());
    const bool ok = response && PQresultStatus(response) == PGRES_COMMAND_OK;
    PQclear(response);
    return ok;
}

bool transaction::active() const noexcept
{
    return state_ && state_->transaction_active();
}

result<savepoint> transaction::make_savepoint()
{
    if (!active() || state_->savepoint_busy())
        return detail::failure("savepoint", "transaction inactive or connection busy");
    auto id = state_->marks.open(*state_);
    if (!id)
        return refql::unexpected(std::move(id.error()));
    return savepoint(state_, *id);
}

transaction::~transaction() noexcept
{
    if (!state_)
        return;
    if (active()) {
        if (state_->busy)
            state_->pending_rollback = true;
        else
            PQclear(PQexec(state_->db.get(), "ROLLBACK"));
    }
    state_->marks.clear();
    state_->guard = false;
}

result<void> transaction::finish(bool commit)
{
    if (!active() || state_->busy)
        return detail::failure("transaction", "transaction inactive or connection busy");
    auto* db = state_->db.get();
    if (commit && !state_->marks.stack.empty())
        return detail::failure("commit", "unfinished savepoint");
    // PostgreSQL would accept COMMIT in a failed transaction as ROLLBACK.
    if (commit && PQtransactionStatus(db) == PQTRANS_INERROR)
        return detail::failure("commit", "transaction aborted, rollback required");
    auto command = commit ? "COMMIT" : "ROLLBACK";
    auto outcome = state_->receive(PQexec(db, command), command);
    if (!active()) {
        state_->marks.clear();
        state_->guard = false;
        state_.reset();
    }
    if (!outcome)
        return refql::unexpected(std::move(outcome.error()));
    return {};
}

} // namespace refql::postgres

namespace refql {
template class basic_savepoint<postgres::detail::connection_state, postgres::transaction>;
} // namespace refql
