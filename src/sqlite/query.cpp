#include "select.hpp"

#include "aggregate.hpp"
#include "identifier.hpp"
#include "reset.hpp"

#include "../sql/keyset.hpp"

namespace refql::sqlite {

namespace {

std::unexpected<error> invalid_query(const char* message)
{
    return detail::failure(SQLITE_MISUSE, "select", message);
}

result<std::string> select_statement(sqlite3* db, select_description query, std::size_t max_slots)
{
    if (auto status = sql::validate(query, max_slots, SQLITE_MISUSE, SQLITE_TOOBIG); !status)
        return std::unexpected(std::move(status.error()));
    auto ordering = [](sql::builder& out, sort_term sort) {
        out.append(sort.direction == sort_direction::ascending ? " ASC" : " DESC");
    };
    if (auto boundary = sql::range_boundary(query.predicate))
        return sql::range_statement(query, *boundary, "main.", '?', detail::append_aggregate, ordering,
                                    sql::range_plan::flat_union, sqlite3_limit(db, SQLITE_LIMIT_COMPOUND_SELECT, -1));
    auto statement = sql::select_buffer(query);
    std::size_t slot = 0;
    sql::append_select(statement, query, "main.", '?', slot, detail::append_aggregate, ordering);
    if (query.has_limit)
        statement.append(" LIMIT ").parameter('?', ++slot);
    else if (query.has_offset)
        statement.append(" LIMIT -1"); // SQLite requires LIMIT before a standalone offset.
    if (query.has_offset)
        statement.append(" OFFSET ").parameter('?', ++slot);
    return std::move(statement).finish();
}

} // namespace

result<statement> prepare_select_handle(connection& db, select_description description)
{
    if (!db.handle())
        return invalid_query("connection is closed");
    const auto max_slots = sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, -1);
    auto sql = select_statement(db.handle(), description, max_slots);
    if (!sql)
        return std::unexpected(std::move(sql.error()));
    return db.prepare(*sql);
}

result<prepared_cursor> prepared_cursor::acquire(statement& stmt, operation_callback<statement> write)
{
    if (!stmt.handle())
        return invalid_query("unavailable prepared SELECT");
    if (stmt.state_.use_count() != 1)
        return detail::failure(SQLITE_BUSY, "select", "prepared SELECT already active");
    prepared_cursor cursor(stmt);
    if (auto bound = write(*cursor.stmt_); !bound)
        return std::unexpected(std::move(bound.error()));
    return cursor;
}

prepared_cursor::~prepared_cursor() noexcept
{
    if (stmt_) {
        detail::reset_guard reset{*stmt_};
    }
}

result<prepared_cursor> open_select(statement& stmt, open_select_request<statement> request)
{
    return prepared_cursor::acquire(stmt, request.write);
}

result<std::optional<row_view>> next_row(prepared_cursor& cursor)
{
    if (!cursor.stmt_)
        return std::nullopt;
    return cursor.stmt_->step();
}

result<void> close_cursor(prepared_cursor& cursor)
{
    if (!cursor.stmt_)
        return {};
    auto reset = cursor.stmt_->reset();
    auto clear = cursor.stmt_->clear_bindings();
    cursor.stmt_.reset();
    if (!reset)
        return reset;
    return clear;
}

result<void> execute_select(statement& stmt, select_request<statement, row_view> request)
{
    auto cursor = prepared_cursor::acquire(stmt, request.write);
    if (!cursor)
        return std::unexpected(std::move(cursor.error()));
    if (auto result = detail::statement_reader::read_all(*cursor->stmt_, request.read); !result)
        return result;
    return close_cursor(*cursor);
}

result<statement> open_select(connection& db, open_select_request<statement> request)
{
    auto stmt = prepare_select_handle(db, request.query);
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    if (auto bound = request.write(*stmt); !bound)
        return std::unexpected(std::move(bound.error()));
    return stmt;
}

result<std::optional<row_view>> next_row(statement& cursor)
{
    return cursor.step();
}

result<void> close_cursor(statement& cursor)
{
    return cursor.finalize();
}

result<void> execute_select(connection& db, select_request<statement, row_view> request)
{
    auto stmt = open_select(db, {request.query, request.write});
    if (!stmt)
        return std::unexpected(std::move(stmt.error()));
    return detail::statement_reader::read_all(*stmt, request.read);
}

} // namespace refql::sqlite
