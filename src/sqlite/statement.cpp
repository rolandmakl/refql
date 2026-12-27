#include <refql/refql.hpp>
#include <refql/sqlite/statement.hpp>
#include "select.hpp"
#include "state.hpp"

#include <cmath>

namespace refql::sqlite {

sqlite3_stmt* statement::handle() const noexcept
{
    return state_ ? state_->stmt : nullptr;
}

result<void> statement::check_binding(int index) const
{
    if (!state_ || state_->status != detail::phase::ready) REFQL_UNLIKELY
        return detail::failure(SQLITE_MISUSE, "bind", "statement is not ready");
    if (index < 1 || index > sqlite3_bind_parameter_count(state_->stmt)) REFQL_UNLIKELY
        return detail::failure(SQLITE_RANGE, "bind", "parameter index out of range");
    return {};
}

result<void> statement::integer_overflow()
{
    return detail::failure(SQLITE_RANGE, "bind", "integer exceeds signed 64-bit range");
}

result<void> statement::bind(int index, std::nullptr_t)
{
    if (auto ok = check_binding(index); !ok) REFQL_UNLIKELY
        return ok;
    return detail::check(state_->connection->db, sqlite3_bind_null(state_->stmt, index), "bind");
}

result<void> statement::bind(int index, std::int64_t value)
{
    if (auto ok = check_binding(index); !ok) REFQL_UNLIKELY
        return ok;
    int rc = sqlite3_bind_int64(state_->stmt, index, value);
    return detail::check(state_->connection->db, rc, "bind");
}

result<void> statement::bind(int index, double value)
{
    if (auto ok = check_binding(index); !ok) REFQL_UNLIKELY
        return ok;
    if (!std::isfinite(value)) REFQL_UNLIKELY
        return detail::failure(SQLITE_MISMATCH, "bind", "expected a finite REAL");
    int rc = sqlite3_bind_double(state_->stmt, index, value);
    return detail::check(state_->connection->db, rc, "bind");
}

result<void> statement::bind(int index, const char* value)
{
    if (!value) REFQL_UNLIKELY
        return detail::failure(SQLITE_MISUSE, "bind", "use nullptr to bind SQL NULL");
    return bind(index, std::string_view(value));
}

result<void> statement::bind(int index, std::string_view value)
{
    if (auto ok = check_binding(index); !ok) REFQL_UNLIKELY
        return ok;
    // A null pointer would bind SQL NULL even for a zero-length value.
    const int rc = sqlite3_bind_text64(state_->stmt, index, value.empty() ? "" : value.data(),
                                       value.size(), SQLITE_TRANSIENT, SQLITE_UTF8);
    return detail::check(state_->connection->db, rc, "bind");
}

result<void> statement::bind(int index, std::span<const std::byte> value)
{
    if (auto ok = check_binding(index); !ok) REFQL_UNLIKELY
        return ok;
    const int rc = value.empty() ? sqlite3_bind_zeroblob(state_->stmt, index, 0)
                                 : sqlite3_bind_blob64(state_->stmt, index, value.data(),
                                                       value.size(), SQLITE_TRANSIENT);
    return detail::check(state_->connection->db, rc, "bind");
}

namespace {

// A local precondition failure can have the same code as a native error.
// Preserve its diagnostic separately and construct the owning error on demand.
struct step_result
{
    int code;
    const char* message = nullptr;

    refql::unexpected<error> failure(const detail::statement_state* state) const
    {
        if (message)
            return detail::failure(code, "step", message);
        return detail::native_error(state->connection->db, code, "step");
    }
};

step_result advance(detail::statement_state* state)
{
    if (!state || state->status == detail::phase::finished)
        return {SQLITE_MISUSE, "statement finalized or needs reset"};
    if (state->connection->rowid_busy)
        return {SQLITE_BUSY, "rowid insert in progress"};

    ++state->generation;
    const int rc = sqlite3_step(state->stmt);
    state->status = rc == SQLITE_ROW ? detail::phase::row : detail::phase::finished;
    return {rc};
}

} // namespace

result<std::optional<row_view>> statement::step()
{
    auto next = advance(state_.get());
    if (next.code == SQLITE_ROW)
        return row_view(state_);
    if (next.code == SQLITE_DONE)
        return std::nullopt;
    return next.failure(state_.get());
}

result<void> detail::statement_reader::read_all(statement& stmt, operation_callback<const row_view> read)
{
    for (;;) {
        auto next = advance(stmt.state_.get());
        if (next.code == SQLITE_DONE)
            return {};
        if (next.code != SQLITE_ROW) REFQL_UNLIKELY
            return next.failure(stmt.state_.get());
        const row_view row(stmt.state_);
        if (auto decoded = read(row); !decoded)
            return decoded;
    }
}

result<void> statement::execute()
{
    if (!state_ || sqlite3_column_count(state_->stmt) != 0)
        return detail::failure(SQLITE_MISUSE, "execute", "expected a statement without columns");
    auto next = step();
    if (!next)
        return refql::unexpected(std::move(next.error()));
    if (next->has_value())
        return detail::failure(SQLITE_MISUSE, "execute", "unexpected result row");
    return {};
}

result<void> statement::reset()
{
    if (!state_)
        return detail::failure(SQLITE_MISUSE, "reset", "statement finalized");
    return detail::check(state_->connection->db, state_->reset(), "reset");
}

result<void> statement::clear_bindings()
{
    if (!state_ || state_->status != detail::phase::ready)
        return detail::failure(SQLITE_MISUSE, "clear_bindings", "statement is not ready");
    return detail::check(state_->connection->db, sqlite3_clear_bindings(state_->stmt),
                         "clear_bindings");
}

result<void> statement::finalize()
{
    if (!state_)
        return {};
    auto state = std::move(state_);
    const int rc = sqlite3_finalize(std::exchange(state->stmt, nullptr));
    return detail::check(state->connection->db, rc, "finalize");
}

} // namespace refql::sqlite
