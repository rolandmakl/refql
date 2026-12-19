#include "select.hpp"

#include "aggregate.hpp"
#include "identifier.hpp"
#include "state.hpp"

#include "../sql/select.hpp"

namespace refql::sqlite {

namespace detail {

// Qualify reads to prevent a missing quoted column becoming a string literal
// on SQLite builds that accept double-quoted strings. Target main like validation.
std::string target(table_metadata table)
{
    return "main." + quote_identifier(table.name);
}

std::string select_sql(table_metadata table)
{
    const source_description root{table};
    select_description query{};
    query.sources = {&root, 1};
    auto fields = sql::projection(query, [&](projection_term term) {
        return sql::qualified({&root, 1}, term.column);
    });
    return "SELECT " + fields + " FROM " + target(table) + " AS t";
}

result<void> read_all(statement& stmt, operation_callback<const row_view> read)
{
    for (;;) {
        auto row = stmt.step();
        if (!row)
            return std::unexpected(std::move(row.error()));
        if (!*row)
            return {};
        if (auto decoded = read(**row); !decoded)
            return decoded;
    }
}

} // namespace detail

namespace {

std::unexpected<error> invalid_query(const char* message)
{
    return detail::failure(SQLITE_MISUSE, "select", message);
}

result<std::string> select_statement(select_description query, std::size_t max_slots)
{
    if (auto status = sql::validate(query, max_slots, SQLITE_MISUSE, SQLITE_TOOBIG); !status)
        return std::unexpected(std::move(status.error()));
    auto expression = [&](projection_term term) {
        if (term.aggregate == aggregate_kind::count_rows)
            return detail::aggregate_sql(term, {});
        auto field = sql::qualified(query.sources, term.column);
        return term.aggregate == aggregate_kind::none ? field : detail::aggregate_sql(term, field);
    };
    auto statement = "SELECT " + sql::projection(query, expression) + sql::from(query, detail::target);
    std::size_t slot = 0;
    if (!query.predicate.empty()) {
        statement += " WHERE ";
        sql::append_predicate(statement, query.predicate, slot, '?', expression);
    }
    statement += sql::group_by(query);
    if (!query.having.empty()) {
        statement += " HAVING ";
        sql::append_predicate(statement, query.having, slot, '?', expression);
    }
    bool first = true;
    for (const auto& sort : query.ordering) {
        statement += first ? " ORDER BY " : ", ";
        first = false;
        statement += expression(sort.expression());
        statement += sort.direction == sort_direction::ascending ? " ASC" : " DESC";
    }
    if (query.has_limit)
        statement += " LIMIT ?" + std::to_string(++slot);
    else if (query.has_offset)
        statement += " LIMIT -1"; // SQLite requires LIMIT before a standalone offset.
    if (query.has_offset)
        statement += " OFFSET ?" + std::to_string(++slot);
    return statement;
}

} // namespace

result<statement> open_select(connection& db, open_select_request<statement> request)
{
    if (!db.handle())
        return invalid_query("connection is closed");
    const auto max_slots = sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, -1);
    auto sql = select_statement(request.query, max_slots);
    if (!sql)
        return std::unexpected(std::move(sql.error()));
    auto stmt = db.prepare(*sql);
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
    return detail::read_all(*stmt, request.read);
}

} // namespace refql::sqlite
