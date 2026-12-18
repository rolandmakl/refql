#include "select.hpp"
#include "aggregate.hpp"
#include "state.hpp"
#include "../sql/select.hpp"

namespace refql::postgres {
namespace {

result<std::string> select_statement(select_description query)
{
    if (auto status = sql::validate(query, 65535, -1, -1); !status)
        return std::unexpected(status.error());
    auto expression = [&](projection_term term) {
        if (term.aggregate == aggregate_kind::count_rows)
            return std::string("COUNT(*)");
        auto field = sql::qualified(query.sources, term.column);
        return term.aggregate == aggregate_kind::none ? field : detail::aggregate_sql(term, field);
    };
    auto statement = "SELECT " + sql::projection(query, expression) + sql::from(query, detail::target);
    std::size_t slot = 0;
    if (!query.predicate.empty())
        statement += " WHERE " + sql::predicate(query.predicate, slot, '$', expression);
    statement += sql::group_by(query);
    if (!query.having.empty())
        statement += " HAVING " + sql::predicate(query.having, slot, '$', expression);
    bool first = true;
    for (const auto& sort : query.ordering) {
        statement += first ? " ORDER BY " : ", ";
        first = false;
        statement += expression(sort.expression());
        statement += sort.direction == sort_direction::ascending ? " ASC NULLS FIRST" : " DESC NULLS LAST";
    }
    if (query.has_limit)
        statement += " LIMIT $" + std::to_string(++slot);
    if (query.has_offset)
        statement += " OFFSET $" + std::to_string(++slot);
    return statement;
}

} // namespace

result<void> execute_select(connection& db, select_request<parameter_list, row_view> request)
{
    auto sql = select_statement(request.query);
    if (!sql)
        return std::unexpected(sql.error());
    parameter_list params;
    if (auto bound = request.write(params); !bound)
        return bound;
    auto rows = db.execute(*sql, params);
    if (!rows)
        return std::unexpected(rows.error());
    return detail::read_all(*rows, request.read);
}

bool cursor::available(const connection& db) noexcept
{
    return db.handle() && !db.state_->busy;
}

result<cursor> open_select(connection& db, open_select_request<parameter_list> request)
{
    auto sql = select_statement(request.query);
    if (!sql)
        return std::unexpected(sql.error());
    parameter_list params;
    if (auto bound = request.write(params); !bound)
        return std::unexpected(bound.error());

    if (!cursor::available(db))
        return detail::failure("stream", "connection unavailable");
    cursor stream(db);
    detail::arguments args(params);
    if (!PQsendQueryParams(db.handle(), sql->c_str(), args.count(), args.types.data(),
                           args.values.data(), args.lengths.data(), args.formats.data(), 1))
        return detail::native_error(db.handle(), nullptr, "stream");
    stream.state_->busy = true;
    if (!PQsetSingleRowMode(db.handle()))
        return detail::failure("stream", "cannot enable single-row mode");
    return stream;
}

// PQgetResult must reach the final null even after early termination or
// failure. Keep the first error for explicit close. Destruction may discard it.
PGresult* cursor::drain() noexcept
{
    current_.reset();
    auto state = std::move(state_);
    if (!state || !state->busy)
        return nullptr;
    auto* db = state->db.get();
    PGresult* error = nullptr;
    auto consume = [&](PGresult* data) {
        if (!data)
            return;
        auto status = PQresultStatus(data);
        if (!error && status != PGRES_SINGLE_TUPLE && status != PGRES_TUPLES_OK
            && status != PGRES_COMMAND_OK)
            error = data;
        else
            PQclear(data);
    };
    while (auto* data = PQgetResult(db))
        consume(data);
    state->busy = false;
    if (std::exchange(state->pending_rollback, false))
        consume(PQexec(db, "ROLLBACK"));
    for (const auto& name : state->pending_close)
        consume(PQclosePrepared(db, name.c_str()));
    state->pending_close.clear();
    return error;
}

cursor::~cursor() noexcept
{
    PQclear(drain());
}

result<void> close_cursor(cursor& stream)
{
    std::unique_ptr<PGresult, decltype(&PQclear)> error(stream.drain(), PQclear);
    if (error)
        return detail::native_error(nullptr, error.get(), "close_cursor");
    return {};
}

result<std::optional<row_view>> next_row(cursor& stream)
{
    stream.current_.reset();
    if (!stream.state_)
        return std::nullopt;
    auto* db = stream.state_->db.get();
    auto* data = PQgetResult(db);
    if (!data)
        return detail::failure("next_row", "missing final query result");
    stream.accept(data);
    switch (PQresultStatus(data)) {
    case PGRES_SINGLE_TUPLE:
        return stream.current_->row(0);
    case PGRES_TUPLES_OK:
        if (auto closed = close_cursor(stream); !closed)
            return std::unexpected(closed.error());
        return std::nullopt;
    default: {
        auto error = detail::native_error(db, data, "next_row");
        (void)close_cursor(stream);
        return error;
    }
    }
}

} // namespace refql::postgres
