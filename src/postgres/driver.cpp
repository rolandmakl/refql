#include "state.hpp"
#include "identifier.hpp"

#include <charconv>
#include <concepts>

namespace refql::postgres {

int client_version() noexcept { return PQlibVersion(); }

namespace detail {

refql::unexpected<error> failure(std::string operation, std::string message)
{
    return refql::unexpected(error{-1, -1, std::move(message), std::move(operation)});
}

result<result_buffer> connection_state::receive(PGresult* raw, const char* operation)
{
    if (!raw)
        return native_error(db.get(), nullptr, operation);
    result_buffer buffer(raw);
    switch (PQresultStatus(raw)) {
    case PGRES_TUPLES_OK:
        buffer.cache_binary_types();
        return buffer;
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

result<void> detail::connection_state::configure_schema(std::string_view name)
{
    if (!valid_identifier(name))
        return failure("open", "invalid schema name");
    if (name != "public") {
        schema = name;
        prefix = quote_identifier(name) + ".";
    }
    return {};
}

std::string_view connection::schema() const noexcept
{
    return state_ ? std::string_view(state_->schema) : std::string_view{};
}

std::string_view connection::schema_prefix() const noexcept
{
    return state_ ? std::string_view(state_->prefix) : std::string_view{};
}

result<connection> connection::open(std::string_view conninfo)
{
    return open(conninfo, "public");
}

result<connection> connection::open(std::string_view conninfo, std::string_view schema)
{
    if (conninfo.find('\0') != conninfo.npos)
        return detail::failure("open", "embedded NUL in connection options");
    auto state = std::make_shared<detail::connection_state>();
    if (auto status = state->configure_schema(schema); !status)
        return refql::unexpected(status.error());
    state->db.reset(PQconnectdb(std::string(conninfo).c_str()));
    return initialize(std::move(state));
}

result<connection> connection::initialize(std::shared_ptr<detail::connection_state> state)
{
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

void result_buffer::cache_binary_types()
{
    // Keep small results allocation-free here. See docs/POSTGRES_MATERIALIZATION.md.
    constexpr int min_rows = 16;
    if (row_count() < min_rows)
        return;
    const int count = column_count();
    if (!count)
        return;
    auto types = std::make_unique_for_overwrite<unsigned[]>(count);
    for (int i = 0; i < count; ++i) {
        if (PQfformat(handle(), i) != 1)
            return;
        types[i] = PQftype(handle(), i);
    }
    // Publish only a fully binary layout. The array follows the result on moves.
    binary_types_ = std::move(types);
}

int result_buffer::row_count() const noexcept { return handle() ? PQntuples(handle()) : 0; }
int result_buffer::column_count() const noexcept { return handle() ? PQnfields(handle()) : 0; }

result<row_view> result_buffer::row(int index) const
{
    if (index < 0 || index >= row_count())
        return detail::failure("row", "invalid row index");
    return row_view(data_, binary_types_.get(), column_count(), index);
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
    if (!valid())
        return detail::failure("row", "expired row");
    return columns_;
}

bool row_view::valid_column(int index) const noexcept
{
    // Access to the result and destruction of its owner are serialized.
    return valid() && index >= 0 && index < columns_;
}

static refql::unexpected<error> invalid_column()
{
    return detail::failure("row", "expired row or invalid column");
}

result<std::string_view> row_view::column_name(int index) const
{
    if (!valid_column(index))
        return invalid_column();
    return std::string_view(PQfname(data_, index));
}

result<unsigned> row_view::column_type(int index) const
{
    if (!valid_column(index))
        return invalid_column();
    return binary_types_ ? binary_types_[index] : PQftype(data_, index);
}

result<bool> row_view::is_null(int index) const
{
    if (!valid_column(index))
        return invalid_column();
    return PQgetisnull(data_, row_, index) != 0;
}

template<class Value>
result<Value> row_view::read_binary(int index, unsigned type) const
{
    if (!valid_column(index))
        return invalid_column();
    const bool matches = binary_types_ ? binary_types_[index] == type
                                       : PQftype(data_, index) == type && PQfformat(data_, index) == 1;
    if (!matches)
        return detail::failure("read", "unexpected PostgreSQL type or format");
    if (PQgetisnull(data_, row_, index)) {
        if constexpr (std::same_as<Value, std::string_view>)
            return detail::failure("read", "unexpected NULL");
        else
            return std::nullopt;
    }
    return std::string_view(PQgetvalue(data_, row_, index), PQgetlength(data_, row_, index));
}

result<std::string_view> row_view::value(int index, unsigned type) const
{
    return read_binary<std::string_view>(index, type);
}

result<std::optional<std::string_view>> row_view::nullable_value(int index, unsigned type) const
{
    return read_binary<std::optional<std::string_view>>(index, type);
}

} // namespace refql::postgres
