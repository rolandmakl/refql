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
    if (state_->rowid_busy)
        return detail::failure(SQLITE_BUSY, "BEGIN", "rowid insert in progress");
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
    if (state_)
        state_->has_guard = false;
}

bool transaction::active() const noexcept
{
    // SQLite can roll back the transaction itself after a statement failure.
    return state_ && !sqlite3_get_autocommit(state_->db);
}

result<void> transaction::finish(const char* operation)
{
    if (!state_)
        return detail::failure(SQLITE_MISUSE, operation, "transaction is inactive");

    if (state_->rowid_busy)
        return detail::failure(SQLITE_BUSY, operation, "rowid insert in progress");
    if (!active()) {
        state_->has_guard = false;
        state_.reset();
        return detail::failure(SQLITE_ABORT, operation, "transaction already ended");
    }

    const auto rc = sqlite3_exec(state_->db, operation, nullptr, nullptr, nullptr);
    auto outcome = detail::check(state_->db, rc, operation);
    // A failed COMMIT may leave the transaction active and in need of rollback.
    if (!active()) {
        state_->has_guard = false;
        state_.reset();
    }
    return outcome;
}

result<void> transaction::commit()
{
    return finish("COMMIT");
}

result<void> transaction::rollback()
{
    return finish("ROLLBACK");
}

} // namespace refql::sqlite
