#include <refql/sqlite/connection.hpp>
#include "state.hpp"

namespace refql::sqlite {

result<transaction> connection::begin_transaction()
{
    return begin_transaction(transaction_mode::deferred);
}

result<transaction> connection::begin_transaction(transaction_mode mode)
{
    if (!state_)
        return detail::failure(SQLITE_MISUSE, "BEGIN", "connection is closed");
    if (state_->rowid_busy || state_->backup_target)
        return detail::failure(SQLITE_BUSY, "BEGIN", "connection is reserved");
    if (state_->has_guard || !sqlite3_get_autocommit(state_->db))
        return detail::failure(SQLITE_MISUSE, "BEGIN", "nested transactions are unsupported");

    const char* sql;
    switch (mode) {
    case transaction_mode::deferred:  sql = "BEGIN"; break;
    case transaction_mode::immediate: sql = "BEGIN IMMEDIATE"; break;
    case transaction_mode::exclusive: sql = "BEGIN EXCLUSIVE"; break;
    default: return detail::failure(SQLITE_MISUSE, "BEGIN", "invalid transaction mode");
    }
    if (const int rc = sqlite3_exec(state_->db, sql, nullptr, nullptr, nullptr); rc != SQLITE_OK)
        return detail::native_error(state_->db, rc, sql);
    return transaction(state_);
}

transaction::transaction(std::shared_ptr<detail::connection_state> state) noexcept
    : state_(std::move(state))
{
    state_->has_guard = true;
}

transaction::~transaction() noexcept
{
    if (active())
        sqlite3_exec(state_->db, "ROLLBACK", nullptr, nullptr, nullptr);
    if (state_) {
        state_->marks.clear();
        state_->has_guard = false;
    }
}

bool detail::connection_state::transaction_active() const noexcept
{
    return !sqlite3_get_autocommit(db);
}

result<void> detail::connection_state::savepoint_command(const std::string& sql)
{
    return check(db, sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr), "savepoint");
}

bool detail::connection_state::cleanup_command(const std::string& sql) noexcept
{
    return sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK;
}

bool transaction::active() const noexcept
{
    return state_ && state_->transaction_active();
}

result<savepoint> transaction::make_savepoint()
{
    if (!active() || state_->savepoint_busy())
        return detail::failure(SQLITE_MISUSE, "savepoint", "transaction inactive or connection busy");
    auto id = state_->marks.open(*state_);
    if (!id)
        return refql::unexpected(std::move(id.error()));
    return savepoint(state_, *id);
}

result<void> transaction::finish(bool commit)
{
    const auto* operation = commit ? "COMMIT" : "ROLLBACK";
    if (!state_)
        return detail::failure(SQLITE_MISUSE, operation, "transaction is inactive");

    if (state_->rowid_busy)
        return detail::failure(SQLITE_BUSY, operation, "rowid insert in progress");
    if (!active()) {
        state_->marks.clear();
        state_->has_guard = false;
        state_.reset();
        return detail::failure(SQLITE_ABORT, operation, "transaction already ended");
    }

    if (commit && !state_->marks.stack.empty())
        return detail::failure(SQLITE_MISUSE, operation, "unfinished savepoint");
    const auto rc = sqlite3_exec(state_->db, operation, nullptr, nullptr, nullptr);
    auto outcome = detail::check(state_->db, rc, operation);
    // A failed COMMIT may leave the transaction active and in need of rollback.
    if (!active()) {
        state_->marks.clear();
        state_->has_guard = false;
        state_.reset();
    }
    return outcome;
}

result<void> transaction::commit()
{
    return finish(true);
}

result<void> transaction::rollback()
{
    return finish(false);
}

} // namespace refql::sqlite

namespace refql {
template class basic_savepoint<sqlite::detail::connection_state, sqlite::transaction>;
} // namespace refql
