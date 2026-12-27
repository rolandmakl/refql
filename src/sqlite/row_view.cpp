#include <refql/sqlite/row_view.hpp>
#include <refql/detail/optional.hpp>
#include "state.hpp"

#include <concepts>
#include <exception>
#include <utility>

namespace refql::sqlite {

row_view::row_view(const std::shared_ptr<detail::statement_state>& state)
    : lifetime_(state)
    , state_(state.get())
    , columns_(sqlite3_column_count(state->stmt))
    , generation_(state->generation)
{ }

bool change_record_source(const row_view& row, refql::detail::record_source& source)
{
    // Force stale rows through the normal checked column lookup.
    return !row.current() || source.changed(row.lifetime_, row.state_->execution);
}

bool row_view::current() const noexcept
{
    // Check lifetime before dereferencing the thread-confined statement.
    return !lifetime_.expired() && state_->generation == generation_;
}

using detail::extract_status;

extract_status row_view::check_column(int index) const noexcept
{
    if (!current())
        return extract_status::stale;
    return index >= 0 && index < columns_ ? extract_status::ok : extract_status::range;
}

refql::unexpected<error> detail::extraction_error(extract_status status)
{
    switch (status) {
    case extract_status::stale:
        return failure(SQLITE_MISUSE, "row", "row is no longer current");
    case extract_status::range:
        return failure(SQLITE_RANGE, "column", "column index out of range");
    case extract_status::text_nomem:
        return failure(SQLITE_NOMEM, "text", "could not read text");
    case extract_status::blob_nomem:
        return failure(SQLITE_NOMEM, "blob", "could not read blob");
    case extract_status::null: // NULL in a required field
    case extract_status::mismatch:
        return failure(SQLITE_MISMATCH, "column", "unexpected SQLite storage class");
    case extract_status::ok:
        std::terminate();
    }
    std::terminate();
}

result<int> row_view::column_count() const
{
    if (!current())
        return detail::extraction_error(extract_status::stale);
    return columns_;
}

result<std::string_view> row_view::column_name(int index) const
{
    if (auto status = check_column(index); status != extract_status::ok)
        return detail::extraction_error(status);
    const char* name = sqlite3_column_name(state_->stmt, index);
    if (!name)
        return detail::failure(SQLITE_NOMEM, "column_name", "could not read column name");
    return std::string_view(name);
}

result<storage_class> row_view::column_type(int index) const
{
    if (auto status = check_column(index); status != extract_status::ok)
        return detail::extraction_error(status);
    switch (sqlite3_column_type(state_->stmt, index)) {
    case SQLITE_INTEGER: return storage_class::integer;
    case SQLITE_FLOAT:   return storage_class::real;
    case SQLITE_TEXT:    return storage_class::text;
    case SQLITE_BLOB:    return storage_class::blob;
    case SQLITE_NULL:    return storage_class::null;
    default: return detail::failure(SQLITE_MISMATCH, "column_type", "unknown storage class");
    }
}

result<bool> row_view::is_null(int index) const
{
    if (auto status = check_column(index); status != extract_status::ok)
        return detail::extraction_error(status);
    return sqlite3_column_type(state_->stmt, index) == SQLITE_NULL;
}

template<class Primitive>
extract_status row_view::read_primitive(int index, Primitive& value) const noexcept
{
    if (auto status = check_column(index); status != extract_status::ok)
        return status;

    auto* stmt = state_->stmt;
    // Storage class can change between rows. Check it before SQLite can coerce the value.
    const int type = sqlite3_column_type(stmt, index);
    if (type == SQLITE_NULL)
        return extract_status::null;

    if constexpr (std::same_as<Primitive, std::int64_t>) {
        if (type != SQLITE_INTEGER)
            return extract_status::mismatch;
        value = sqlite3_column_int64(stmt, index);
    } else if constexpr (std::same_as<Primitive, double>) {
        if (type != SQLITE_FLOAT)
            return extract_status::mismatch;
        value = sqlite3_column_double(stmt, index);
    } else if constexpr (std::same_as<Primitive, std::string_view>) {
        if (type != SQLITE_TEXT)
            return extract_status::mismatch;
        const auto* data = sqlite3_column_text(stmt, index);
        if (!data)
            return extract_status::text_nomem;
        value = std::string_view(reinterpret_cast<const char*>(data), sqlite3_column_bytes(stmt, index));
    } else {
        static_assert(std::same_as<Primitive, std::span<const std::byte>>);
        if (type != SQLITE_BLOB)
            return extract_status::mismatch;
        const auto* data = static_cast<const std::byte*>(sqlite3_column_blob(stmt, index));
        // SQLite returns a null pointer for a zero-byte BLOB.
        if (!data) {
            if (sqlite3_errcode(sqlite3_db_handle(stmt)) == SQLITE_NOMEM)
                return extract_status::blob_nomem;
            value = {};
        } else {
            value = Primitive(data, sqlite3_column_bytes(stmt, index));
        }
    }
    return extract_status::ok;
}

// Export the four driver instantiations used by header-defined codecs.
template extract_status row_view::read_primitive(int, std::int64_t&) const noexcept;
template extract_status row_view::read_primitive(int, double&) const noexcept;
template extract_status row_view::read_primitive(int, std::string_view&) const noexcept;
template extract_status row_view::read_primitive(int, std::span<const std::byte>&) const noexcept;

template<class Value>
result<Value> row_view::extract(int index) const
{
    typename refql::detail::unwrap_optional<Value>::type value;
    auto status = read_primitive(index, value);
    if (status == extract_status::ok)
        return value;
    if constexpr (refql::detail::is_optional<Value>) {
        if (status == extract_status::null)
            return std::nullopt;
    }
    return detail::extraction_error(status);
}

result<std::int64_t> row_view::integer(int index) const
{
    return extract<std::int64_t>(index);
}

result<double> row_view::real(int index) const
{
    return extract<double>(index);
}

result<std::string_view> row_view::text(int index) const
{
    return extract<std::string_view>(index);
}

result<std::span<const std::byte>> row_view::blob(int index) const
{
    return extract<std::span<const std::byte>>(index);
}

result<std::optional<std::int64_t>> row_view::nullable_integer(int index) const
{
    return extract<std::optional<std::int64_t>>(index);
}

result<std::optional<double>> row_view::nullable_real(int index) const
{
    return extract<std::optional<double>>(index);
}

result<std::optional<std::string_view>> row_view::nullable_text(int index) const
{
    return extract<std::optional<std::string_view>>(index);
}

result<std::optional<std::span<const std::byte>>> row_view::nullable_blob(int index) const
{
    return extract<std::optional<std::span<const std::byte>>>(index);
}

} // namespace refql::sqlite
