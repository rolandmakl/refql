#include "select.hpp"
#include "aggregate.hpp"
#include "state.hpp"
#include "../sql/select.hpp"

namespace refql::postgres {
namespace {

// A plain primary key can use the index's native ordering. A left join
// can introduce NULLs even for a key on the newly added source.
bool non_null_key(const select_description& query, const sort_term& sort)
{
    if (sort.aggregate != aggregate_kind::none)
        return false;
    const auto [source, field] = sort.column;
    if (source != 0 && query.joins[source - 1].kind == join_kind::left)
        return false;
    return query.sources[source].table.columns[field].primary_key;
}

} // namespace

result<std::string> detail::select_statement(select_description query, parameter_list& params)
{
    if (auto status = sql::validate(query, 65535, -1, -1); !status)
        return std::unexpected(std::move(status.error()));
    auto expression = [&](projection_term term) {
        if (term.aggregate == aggregate_kind::count_rows)
            return std::string("COUNT(*)");
        auto field = sql::qualified(query.sources, term.column);
        return term.aggregate == aggregate_kind::none ? field : detail::aggregate_sql(term, field);
    };
    auto statement = "SELECT " + sql::projection(query, expression) + sql::from(query, detail::target);
    std::size_t slot = 0;
    if (!query.predicate.empty()) {
        statement += " WHERE ";
        sql::append_predicate(statement, query.predicate, slot, '$', expression);
    }
    statement += sql::group_by(query);
    if (!query.having.empty()) {
        statement += " HAVING ";
        sql::append_predicate(statement, query.having, slot, '$', expression);
    }
    bool first = true;
    for (const auto& sort : query.ordering) {
        statement += first ? " ORDER BY " : ", ";
        first = false;
        statement += expression(sort.expression());
        const bool ascending = sort.direction == sort_direction::ascending;
        statement += ascending ? " ASC" : " DESC";
        if (!non_null_key(query, sort))
            statement += ascending ? " NULLS FIRST" : " NULLS LAST";
    }
    if (query.has_limit)
        statement += " LIMIT $" + std::to_string(++slot);
    if (query.has_offset)
        statement += " OFFSET $" + std::to_string(++slot);
    params.reserve(slot);
    return statement;
}

result<void> execute_select(connection& db, select_request<parameter_list, row_view> request)
{
    parameter_list params;
    auto sql = detail::select_statement(request.query, params);
    if (!sql)
        return std::unexpected(std::move(sql.error()));
    if (auto bound = request.write(params); !bound)
        return bound;
    auto rows = db.execute(*sql, params);
    if (!rows)
        return std::unexpected(std::move(rows.error()));
    return detail::read_all(*rows, request.read, request.reserve);
}

result<prepared_statement> prepare_select_handle(connection& db, select_description query)
{
    parameter_list params;
    auto sql = detail::select_statement(query, params);
    if (!sql)
        return std::unexpected(std::move(sql.error()));
    return db.prepare(*sql);
}

result<void> execute_select(prepared_statement& stmt, select_request<parameter_list, row_view> request)
{
    parameter_list params;
    params.reserve(stmt.parameter_count());
    if (auto bound = request.write(params); !bound)
        return bound;
    auto rows = stmt.execute(params);
    if (!rows)
        return std::unexpected(std::move(rows.error()));
    return detail::read_all(*rows, request.read, request.reserve);
}

result<cursor> cursor::start(auto& target, const parameter_list& params, const char* sql)
{
    const auto& state = target.state_;
    if (!state || !state->db || state->busy)
        return detail::failure("stream", "connection unavailable");
    auto* db = state->db.get();
    detail::arguments args(params);
    int sent;
    if constexpr (std::same_as<decltype(target), prepared_statement&>) {
        if (target.types_ != args.types)
            return detail::failure("stream", "parameter count or binary types differ from prepared statement");
        sent = PQsendQueryPrepared(db, target.name_.c_str(), args.count(), args.values.data(),
                                   args.lengths.data(), args.formats.data(), 1);
    } else {
        sent = PQsendQueryParams(db, sql, args.count(), args.types.data(), args.values.data(),
                                 args.lengths.data(), args.formats.data(), 1);
    }
    if (!sent)
        return detail::native_error(db, nullptr, "stream");
    cursor stream(state);
    state->busy = true;
    if (!PQsetSingleRowMode(db))
        return detail::failure("stream", "cannot enable single-row mode");
    return stream;
}

result<cursor> open_select(prepared_statement& stmt, open_select_request<parameter_list> request)
{
    parameter_list params;
    params.reserve(stmt.parameter_count());
    if (auto bound = request.write(params); !bound)
        return std::unexpected(std::move(bound.error()));
    return cursor::start(stmt, params);
}

result<cursor> open_select(connection& db, open_select_request<parameter_list> request)
{
    parameter_list params;
    auto sql = detail::select_statement(request.query, params);
    if (!sql)
        return std::unexpected(std::move(sql.error()));
    if (auto bound = request.write(params); !bound)
        return std::unexpected(std::move(bound.error()));
    return cursor::start(db, params, sql->c_str());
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
            return std::unexpected(std::move(closed.error()));
        return std::nullopt;
    default: {
        auto error = detail::native_error(db, data, "next_row");
        (void)close_cursor(stream);
        return error;
    }
    }
}

} // namespace refql::postgres
