#include <refql/sqlite/row_view.hpp>
#include <refql/detail/optional.hpp>
#include "state.hpp"

#include <concepts>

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

int row_view::check_column(int index) const noexcept
{
    if (!current())
        return SQLITE_MISUSE;
    return index >= 0 && index < columns_ ? SQLITE_OK : SQLITE_RANGE;
}

static std::unexpected<error> column_error(int code)
{
    if (code == SQLITE_MISUSE)
        return detail::failure(code, "row", "row is no longer current");
    if (code == SQLITE_RANGE)
        return detail::failure(code, "column", "column index out of range");
    return detail::failure(code, "column", "unexpected SQLite storage class");
}

result<int> row_view::column_count() const
{
    if (!current())
        return column_error(SQLITE_MISUSE);
    return columns_;
}

result<std::string_view> row_view::column_name(int index) const
{
    if (int rc = check_column(index); rc != SQLITE_OK)
        return column_error(rc);
    const char* name = sqlite3_column_name(state_->stmt, index);
    if (!name)
        return detail::failure(SQLITE_NOMEM, "column_name", "could not read column name");
    return std::string_view(name);
}

result<storage_class> row_view::column_type(int index) const
{
    if (int rc = check_column(index); rc != SQLITE_OK)
        return column_error(rc);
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
    if (int rc = check_column(index); rc != SQLITE_OK)
        return column_error(rc);
    return sqlite3_column_type(state_->stmt, index) == SQLITE_NULL;
}

template<class Value>
result<Value> row_view::extract(int index) const
{
    if (int rc = check_column(index); rc != SQLITE_OK)
        return column_error(rc);
    auto* stmt = state_->stmt;
    // Storage class can change between rows. Check it before SQLite can coerce the value.
    const int type = sqlite3_column_type(stmt, index);
    if constexpr (refql::detail::is_optional<Value>) {
        if (type == SQLITE_NULL)
            return std::nullopt;
    }

    using raw = typename refql::detail::unwrap_optional<Value>::type;
    if constexpr (std::same_as<raw, std::int64_t>) {
        if (type != SQLITE_INTEGER)
            return column_error(SQLITE_MISMATCH);
        return sqlite3_column_int64(stmt, index);
    } else if constexpr (std::same_as<raw, double>) {
        if (type != SQLITE_FLOAT)
            return column_error(SQLITE_MISMATCH);
        return sqlite3_column_double(stmt, index);
    } else if constexpr (std::same_as<raw, std::string_view>) {
        if (type != SQLITE_TEXT)
            return column_error(SQLITE_MISMATCH);
        const auto* data = sqlite3_column_text(stmt, index);
        if (!data)
            return detail::failure(SQLITE_NOMEM, "text", "could not read text");
        return std::string_view(reinterpret_cast<const char*>(data), sqlite3_column_bytes(stmt, index));
    } else {
        static_assert(std::same_as<raw, std::span<const std::byte>>);
        if (type != SQLITE_BLOB)
            return column_error(SQLITE_MISMATCH);
        const auto* data = static_cast<const std::byte*>(sqlite3_column_blob(stmt, index));
        // SQLite returns a null pointer for a zero-byte BLOB.
        if (!data) {
            if (sqlite3_errcode(sqlite3_db_handle(stmt)) == SQLITE_NOMEM)
                return detail::failure(SQLITE_NOMEM, "blob", "could not read blob");
            return raw{};
        }
        return raw(data, sqlite3_column_bytes(stmt, index));
    }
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
