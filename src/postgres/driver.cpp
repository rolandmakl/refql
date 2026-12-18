#include "state.hpp"

#include <charconv>

namespace refql::postgres {

int client_version() noexcept { return PQlibVersion(); }

namespace detail {

std::unexpected<error> failure(std::string operation, std::string message)
{
    return std::unexpected(error{-1, -1, std::move(message), std::move(operation)});
}

std::unexpected<error> native_error(PGconn* db, PGresult* result, const char* operation)
{
    const char* state = result ? PQresultErrorField(result, PG_DIAG_SQLSTATE) : nullptr;
    auto message = result ? PQresultErrorMessage(result) : PQerrorMessage(db);
    int status = result ? PQresultStatus(result) : -1;
    return std::unexpected(error{status, status, message, operation, state ? state : ""});
}

result<result_buffer> connection_state::receive(PGresult* raw, const char* operation)
{
    if (!raw)
        return native_error(db.get(), nullptr, operation);
    result_buffer buffer(raw);
    switch (PQresultStatus(raw)) {
    case PGRES_TUPLES_OK:
    case PGRES_COMMAND_OK:
        return buffer;
    case PGRES_COPY_IN:
    case PGRES_COPY_OUT:
    case PGRES_COPY_BOTH:
        // COPY requires a separate protocol. Never reuse a half-consumed session.
        db.reset();
        return failure(operation, "COPY unsupported, connection closed");
    default:
        return native_error(db.get(), raw, operation);
    }
}

} // namespace detail

result<connection> connection::open(std::string_view conninfo)
{
    if (conninfo.contains('\0'))
        return detail::failure("open", "embedded NUL in connection options");
    auto state = std::make_shared<detail::connection_state>();
    state->db.reset(PQconnectdb(std::string(conninfo).c_str()));
    if (!state->db)
        return detail::failure("open", "libpq allocation failed");
    auto db = state->db.get();
    if (PQstatus(db) != CONNECTION_OK || PQsetClientEncoding(db, "UTF8") != 0)
        return detail::native_error(db, nullptr, "open");
    return connection(std::move(state));
}

PGconn* connection::handle() const noexcept { return state_ ? state_->db.get() : nullptr; }

result<void> connection::close()
{
    if (state_.use_count() > 1)
        return detail::failure("close", "connection has active dependents");
    state_.reset();
    return {};
}

result_buffer::result_buffer(PGresult* data) : data_(data, PQclear) {}

int result_buffer::row_count() const noexcept { return handle() ? PQntuples(handle()) : 0; }
int result_buffer::column_count() const noexcept { return handle() ? PQnfields(handle()) : 0; }

result<row_view> result_buffer::row(int index) const
{
    if (index < 0 || index >= row_count())
        return detail::failure("row", "invalid row index");
    return row_view(data_, index);
}

result<std::int64_t> result_buffer::affected_rows() const
{
    if (!handle())
        return detail::failure("affected_rows", "empty result");
    std::string_view count = PQcmdTuples(handle());
    std::int64_t n{};
    auto end = count.data() + count.size();
    auto [ptr, ec] = std::from_chars(count.data(), end, n);
    if (ec != std::errc{} || ptr != end || n < 0)
        return detail::failure("affected_rows", "no valid row count");
    return n;
}

result<int> row_view::column_count() const
{
    auto owner = owner_.lock();
    if (!owner)
        return detail::failure("row", "expired row");
    return PQnfields(owner.get());
}

result<PGresult*> row_view::checked(int index) const
{
    auto owner = owner_.lock();
    if (!owner || index < 0 || index >= PQnfields(owner.get()))
        return detail::failure("row", "expired row or invalid column");
    return owner.get();
}

result<std::string_view> row_view::column_name(int index) const
{
    return checked(index).transform([&](auto* data) { return std::string_view(PQfname(data, index)); });
}

result<unsigned> row_view::column_type(int index) const
{
    return checked(index).transform([&](auto* data) { return PQftype(data, index); });
}

result<bool> row_view::is_null(int index) const
{
    return checked(index).transform([&](auto* data) { return PQgetisnull(data, row_, index) != 0; });
}

result<std::string_view> row_view::value(int index, unsigned type) const
{
    auto data = checked(index);
    if (!data)
        return std::unexpected(data.error());
    if (PQftype(*data, index) != type || PQfformat(*data, index) != 1)
        return detail::failure("read", "unexpected PostgreSQL type or format");
    if (PQgetisnull(*data, row_, index))
        return detail::failure("read", "unexpected NULL");
    return std::string_view(PQgetvalue(*data, row_, index), PQgetlength(*data, row_, index));
}

} // namespace refql::postgres
