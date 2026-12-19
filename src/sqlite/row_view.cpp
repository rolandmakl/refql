#include <refql/sqlite/row_view.hpp>
#include "state.hpp"

namespace refql::sqlite {

row_view::row_view(const std::shared_ptr<detail::statement_state>& state)
    : lifetime_(state)
    , state_(state.get())
    , columns_(sqlite3_column_count(state->stmt))
    , generation_(state->generation)
{ }

result<sqlite3_stmt*> row_view::current() const
{
    // The statement is thread-confined. No user code runs between the
    // lifetime check and the native access. Check before dereferencing.
    if (lifetime_.expired() || state_->generation != generation_)
        return detail::failure(SQLITE_MISUSE, "row", "row is no longer current");
    return state_->stmt;
}

result<sqlite3_stmt*> row_view::column(int index, int required_type) const
{
    auto stmt = current();
    if (!stmt)
        return stmt;
    if (index < 0 || index >= columns_)
        return detail::failure(SQLITE_RANGE, "column", "column index out of range");
    if (required_type && sqlite3_column_type(*stmt, index) != required_type)
        return detail::failure(SQLITE_MISMATCH, "column", "unexpected SQLite storage class");
    return stmt;
}

result<int> row_view::column_count() const
{
    return current().transform([this](auto*) { return columns_; });
}

result<std::string_view> row_view::column_name(int index) const
{
    auto stmt = column(index);
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    const char* name = sqlite3_column_name(*stmt, index);
    if (!name)
        return detail::failure(SQLITE_NOMEM, "column_name", "could not read column name");
    return std::string_view(name);
}

result<storage_class> row_view::column_type(int index) const
{
    auto stmt = column(index);
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    switch (sqlite3_column_type(*stmt, index)) {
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
    return column_type(index).transform([](storage_class type) {
        return type == storage_class::null;
    });
}

result<std::int64_t> row_view::integer(int index) const
{
    return column(index, SQLITE_INTEGER).transform([index](sqlite3_stmt* stmt) -> std::int64_t {
        return sqlite3_column_int64(stmt, index);
    });
}

result<double> row_view::real(int index) const
{
    return column(index, SQLITE_FLOAT).transform([index](sqlite3_stmt* stmt) {
        return sqlite3_column_double(stmt, index);
    });
}

result<std::string_view> row_view::text(int index) const
{
    auto stmt = column(index, SQLITE_TEXT);
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    const auto data = sqlite3_column_text(*stmt, index);
    if (!data)
        return detail::failure(SQLITE_NOMEM, "text", "could not read text");
    return std::string_view(reinterpret_cast<const char*>(data), sqlite3_column_bytes(*stmt, index));
}

result<std::span<const std::byte>> row_view::blob(int index) const
{
    auto stmt = column(index, SQLITE_BLOB);
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    const auto data = static_cast<const std::byte*>(sqlite3_column_blob(*stmt, index));
    // SQLite returns a null pointer for a zero-byte BLOB.
    if (!data) {
        if (sqlite3_errcode(sqlite3_db_handle(*stmt)) == SQLITE_NOMEM)
            return detail::failure(SQLITE_NOMEM, "blob", "could not read blob");
        return std::span<const std::byte>{};
    }
    return std::span<const std::byte>(data, sqlite3_column_bytes(*stmt, index));
}

} // namespace refql::sqlite
