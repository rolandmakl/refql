#include "select.hpp"
#include "../sql/relationship.hpp"

#include "aggregate.hpp"
#include "identifier.hpp"
#include "reset.hpp"

#include "../sql/insert.hpp"
#include "../sql/keyset.hpp"
#include "../sql/combination.hpp"

namespace refql::sqlite {

namespace {

refql::unexpected<error> invalid_query(const char* message)
{
    return detail::failure(SQLITE_MISUSE, "select", message);
}

void append_order(sql::builder& out, sort_term sort)
{
    out.append(sort.direction == sort_direction::ascending ? " ASC" : " DESC");
}

result<std::string> select_statement(sqlite3* db, sql::ast::select_statement query, std::size_t max_slots)
{
    if (query.combination)
        return sql::combination_sql(query, "main.", '?', max_slots, detail::append_aggregate,
            [](sql::builder& text, sort_term sort, const auto&) { append_order(text, sort); }, detail::json_support());
    if (auto status = sql::validate(query, max_slots, SQLITE_MISUSE, SQLITE_TOOBIG); !status)
        return refql::unexpected(std::move(status.error()));
    if (auto boundary = sql::range_boundary(query.predicate))
        return sql::range_statement(query, *boundary, "main.", '?', detail::append_aggregate, append_order,
                                    sql::range_plan::flat_union, sqlite3_limit(db, SQLITE_LIMIT_COMPOUND_SELECT, -1),
                                    detail::json_support());
    auto statement = sql::select_buffer(query, detail::json_support());
    std::size_t slot = 0;
    sql::append_select(statement, query, "main.", '?', slot, detail::append_aggregate, append_order);
    if (query.has_limit)
        statement.append(" LIMIT ").parameter('?', ++slot);
    else if (query.has_offset)
        statement.append(" LIMIT -1"); // SQLite requires LIMIT before a standalone offset.
    if (query.has_offset)
        statement.append(" OFFSET ").parameter('?', ++slot);
    return std::move(statement).finish();
}

} // namespace

std::size_t relationship_capacity(connection& db)
{
    return db.handle() ? sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, -1) : 0;
}

result<statement> prepare_relationship(connection& db, table_metadata, relationship_request request)
{
    auto text = sql::relationship_sql(request, "main.", '?', relationship_capacity(db),
        detail::append_aggregate, append_order, [](sql::builder&, std::size_t) {}, detail::json_support());
    if (!text)
        return refql::unexpected(std::move(text.error()));
    return db.prepare(*text);
}

result<statement> prepare_insert_handle(connection& db, sql::ast::insert_statement description)
{
    if (!db.handle())
        return detail::failure(SQLITE_MISUSE, "insert", "connection is closed");
    auto maximum = sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, -1);
    auto text = sql::insert_sql(description, "main.", '?', maximum, [&](sql::ast::select_statement source) {
        return select_statement(db.handle(), source, maximum);
    }, detail::json_support());
    if (!text)
        return refql::unexpected(std::move(text.error()));
    return db.prepare(*text);
}

result<void> execute_create_view(connection& db, std::string_view name,
                                 std::span<const std::string_view> columns, sql::ast::select_statement query)
{
    // The checked aggregates call a SQLITE_DIRECTONLY function. Never
    // persist a definition which would fail later when the view is read.
    auto checked = [](const auto& term) { return term.input != aggregate_input::none; };
    if (std::ranges::any_of(query.projection, [](auto term) { return term.computed(); })
        || std::ranges::any_of(query.projection, checked) || std::ranges::any_of(query.ordering, checked)
        || std::ranges::any_of(query.having, checked))
        return detail::failure(SQLITE_MISUSE, "create_view", "aggregate requires direct execution");
    return sql::create_view(db, "main.", {name, columns, query}, detail::append_aggregate,
                            append_order);
}

static result<statement> prepare_read(connection& db, sql::ast::select_statement description, bool explain)
{
    if (!db.handle())
        return invalid_query("connection is closed");
    const auto max_slots = sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, -1);
    auto sql = select_statement(db.handle(), description, max_slots);
    if (!sql)
        return refql::unexpected(std::move(sql.error()));
    if (explain)
        return db.prepare("EXPLAIN QUERY PLAN " + *sql);
    return db.prepare(*sql);
}

result<statement> prepare_select_handle(connection& db, sql::ast::select_statement description)
{
    return prepare_read(db, description, false);
}

namespace detail {
result<statement> prepare_plan(connection& db, sql::ast::select_statement description)
{
    return prepare_read(db, description, true);
}
} // namespace detail

result<prepared_cursor> prepared_cursor::acquire(statement& stmt, operation_callback<statement> write)
{
    if (!stmt.handle())
        return invalid_query("unavailable prepared SELECT");
    if (stmt.state_.use_count() != 1)
        return detail::failure(SQLITE_BUSY, "select", "prepared SELECT already active");
    prepared_cursor cursor(stmt);
    if (auto bound = write(*cursor.stmt_); !bound)
        return refql::unexpected(std::move(bound.error()));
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
        return refql::unexpected(std::move(cursor.error()));
    if (auto result = detail::statement_reader::read_all(*cursor->stmt_, request.read); !result)
        return result;
    return close_cursor(*cursor);
}

result<statement> open_select(connection& db, open_select_request<statement> request)
{
    auto stmt = prepare_select_handle(db, request.query);
    if (!stmt)
        return refql::unexpected(std::move(stmt.error()));
    if (auto bound = request.write(*stmt); !bound)
        return refql::unexpected(std::move(bound.error()));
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
        return refql::unexpected(std::move(stmt.error()));
    return detail::statement_reader::read_all(*stmt, request.read);
}

} // namespace refql::sqlite
