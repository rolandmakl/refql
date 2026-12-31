#include "select.hpp"
#include "identifier.hpp"
#include "../sql/relationship.hpp"
#include "aggregate.hpp"
#include "state.hpp"
#include "../sql/insert.hpp"
#include "../sql/keyset.hpp"
#include "../sql/combination.hpp"

#include <chrono>
#include <limits>

namespace refql::postgres {
namespace {

// A required column can use the index's native ordering. A left join
// can introduce NULLs even for a required field on the newly added source.
bool non_null_column(const sql::ast::select_statement& query, const sort_term& sort)
{
    if (sort.related_count || sort.column.source_index == column_ref::computed || sort.aggregate != aggregate_kind::none)
        return false;
    const auto [source, field] = sort.column;
    if (query.sources[source].table.columns[field].nullable)
        return false;
    if (source == 0)
        return true;

    // Only the first ON term of each join introduces a source.
    std::size_t joined = 0;
    for (const auto& term : query.joins) {
        if (term.continuation)
            continue;
        if (++joined == source)
            return term.kind == join_kind::inner;
    }
    return false;
}

// Recognize only the complete predicate tree for a > x OR (a = y AND k > z)
// or its descending counterpart. The two bounds on a are independent.
void append_ordered_guard(sql::builder& out, const sql::ast::select_statement& query)
{
    using enum expression_op;
    const auto nodes = query.predicate;
    const auto order = query.ordering;
    if (!query.ordered_counts.empty() || nodes.size() != 5 || order.size() != 2 || !query.has_limit || query.has_offset
        || query.sources.size() != 1 || !query.grouping.empty())
        return;

    const auto& table = query.sources.front().table;
    const auto first = order[0].column;
    const auto key = order[1].column;
    if (first == key || !refql::detail::comparable_order(table, order)
        || !table.columns[first.field_index].integer || !table.columns[key.field_index].integer)
        return;

    const bool ascending = order[0].direction == sort_direction::ascending;
    const auto later = ascending ? greater : less;
    if (nodes.back().operation != logical_or) return;
    auto left = sql::ast::child(nodes, 0);
    auto right = sql::ast::child(nodes, 1);
    if (right.back().operation != logical_and) return;
    auto matches = [](auto tree, expression_op op, column_ref column) {
        return tree.size() == 1 && !tree.front().compares_fields()
            && tree.front().operation == op && tree.front().column == column;
    };
    if (!matches(left, later, first)
        || !matches(sql::ast::child(right, 0), equal, first)
        || !matches(sql::ast::child(right, 1), later, key))
        return;

    // Both branches imply (a, k) > (min(x, y), z). Give the planner an
    // index start while keeping the original filter for unequal x and y.
    // Validation fixes the three comparison slots at $1, $2 and $3.
    out.append(" AND (");
    sql::append_column(out, query.sources, first);
    out.append(", ");
    sql::append_column(out, query.sources, key);
    out.append(ascending ? ") > (LEAST($1, $2), $3)" : ") < (GREATEST($1, $2), $3)");
}

void append_order(sql::builder& out, sort_term sort, const sql::ast::select_statement& query)
{
    bool ascending = sort.direction == sort_direction::ascending;
    out.append(ascending ? " ASC" : " DESC");
    if (!non_null_column(query, sort))
        out.append(ascending ? " NULLS FIRST" : " NULLS LAST");
}

} // namespace

std::size_t relationship_capacity(connection&) { return 65535; }

result<prepared_statement> prepare_relationship(connection& db, table_definition table, relationship_request request)
{
    for (auto column : request.match)
        if (column.field_index >= table.types.size())
            return refql::unexpected(error{-1, -1, "invalid relationship column", "include"});
    auto text = sql::relationship_sql(request, db.schema_prefix(), '$', relationship_capacity(db),
        detail::append_aggregate,
        [&](sql::builder& out, sort_term term) { append_order(out, term, request.query); },
        [&](sql::builder& out, std::size_t i) { out.append("::").append(detail::type_name(table.types[i])); });
    if (!text)
        return refql::unexpected(std::move(text.error()));
    return db.prepare(*text);
}

result<prepared_statement> prepare_insert_handle(connection& db, sql::ast::insert_statement description)
{
    auto text = sql::insert_sql(description, db.schema_prefix(), '$', 65535, [&](sql::ast::select_statement source) {
        parameter_list params;
        return detail::select_statement(source, params, db.schema_prefix());
    });
    if (!text)
        return refql::unexpected(std::move(text.error()));
    return db.prepare(*text);
}

result<void> execute_create_view(connection& db, std::string_view name,
                                 std::span<const std::string_view> columns, sql::ast::select_statement query)
{
    return sql::create_view(db, db.schema_prefix(), {name, columns, query}, detail::append_aggregate,
                            [&](sql::builder& out, sort_term sort) { append_order(out, sort, query); });
}

result<std::string> detail::select_statement(sql::ast::select_statement query, parameter_list& params, std::string_view schema)
{
    if (query.combination)
        return sql::combination_sql(query, schema, '$', 65535, detail::append_aggregate, append_order);
    if (auto status = sql::validate(query, 65535, -1, -1); !status)
        return refql::unexpected(std::move(status.error()));
    auto ordering = [&](sql::builder& out, sort_term sort) { append_order(out, sort, query); };
    if (auto boundary = sql::range_boundary(query.predicate)) {
        const auto plan = refql::detail::indexed_order(query.sources.front().table, query.ordering, false)
            ? sql::range_plan::limited_union : sql::range_plan::filter;
        params.reserve(boundary->operand_index - 1 + boundary->operand_count + query.has_limit);
        return sql::range_statement(query, *boundary, schema, '$', detail::append_aggregate, ordering, plan);
    }
    auto statement = sql::select_buffer(query);
    std::size_t slot = 0;
    sql::append_select(statement, query, schema, '$', slot, detail::append_aggregate, ordering,
                       append_ordered_guard);
    if (query.has_limit)
        statement.append(" LIMIT ").parameter('$', ++slot);
    if (query.has_offset)
        statement.append(" OFFSET ").parameter('$', ++slot);
    params.reserve(slot);
    return std::move(statement).finish();
}

result<void> execute_select(connection& db, select_request<parameter_list, row_view> request)
{
    parameter_list params;
    auto sql = detail::select_statement(request.query, params, db.schema_prefix());
    if (!sql)
        return refql::unexpected(std::move(sql.error()));
    if (auto bound = request.write(params); !bound)
        return bound;
    auto rows = db.execute(*sql, params);
    if (!rows)
        return refql::unexpected(std::move(rows.error()));
    return detail::read_all(*rows, request.read, request.reserve);
}

result<prepared_statement> prepare_select_handle(connection& db, sql::ast::select_statement query)
{
    parameter_list params;
    auto sql = detail::select_statement(query, params, db.schema_prefix());
    if (!sql)
        return refql::unexpected(std::move(sql.error()));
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
        return refql::unexpected(std::move(rows.error()));
    return detail::read_all(*rows, request.read, request.reserve);
}

result<cursor> cursor::start(auto& target, const parameter_list& params, chunked options,
                             active_wait wait, const char* sql)
{
    if (!options.rows || options.rows > std::numeric_limits<int>::max())
        return detail::failure("stream", "chunk size must be in [1, INT_MAX]");
    if (wait.budget.count() < 0)
        return detail::failure("stream", "active wait budget must be nonnegative");
    if (options.rows == 1 && wait.budget.count())
        return detail::failure("stream", "active waiting requires a chunk size greater than one");
    const auto& state = target.state_;
    if (!state || !state->db || state->busy)
        return detail::failure("stream", "connection unavailable");
    auto* db = state->db.get();
    cursor stream(state);
    if (options.rows > 1) {
        stream.chunk_ = std::make_unique<chunk_position>();
        stream.chunk_->wait = wait.budget;
    }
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
    state->busy = true;
    if (stream.chunk_) {
        if (!PQsetChunkedRowsMode(db, static_cast<int>(options.rows)))
            return detail::failure("stream", "cannot enable chunked mode");
    } else if (!PQsetSingleRowMode(db)) {
        return detail::failure("stream", "cannot enable single-row mode");
    }
    return stream;
}

result<cursor> open_select(prepared_statement& stmt, open_select_request<parameter_list> request)
{
    return open_select(stmt, request, chunked{1});
}

result<cursor> open_select(prepared_statement& stmt, open_select_request<parameter_list> request, chunked options)
{
    return open_select(stmt, request, options, active_wait{std::chrono::microseconds::zero()});
}

result<cursor> open_select(prepared_statement& stmt, open_select_request<parameter_list> request,
                           chunked options, active_wait wait)
{
    parameter_list params;
    params.reserve(stmt.parameter_count());
    if (auto bound = request.write(params); !bound)
        return refql::unexpected(std::move(bound.error()));
    return cursor::start(stmt, params, options, wait);
}

result<cursor> open_select(connection& db, open_select_request<parameter_list> request)
{
    return open_select(db, request, chunked{1});
}

result<cursor> open_select(connection& db, open_select_request<parameter_list> request, chunked options)
{
    return open_select(db, request, options, active_wait{std::chrono::microseconds::zero()});
}

result<cursor> open_select(connection& db, open_select_request<parameter_list> request,
                           chunked options, active_wait wait)
{
    parameter_list params;
    auto sql = detail::select_statement(request.query, params, db.schema_prefix());
    if (!sql)
        return refql::unexpected(std::move(sql.error()));
    if (auto bound = request.write(params); !bound)
        return refql::unexpected(std::move(bound.error()));
    return cursor::start(db, params, options, wait, sql->c_str());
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
    while (auto* data = PQgetResult(db)) {
        auto status = PQresultStatus(data);
        if (!error && status != PGRES_SINGLE_TUPLE && status != PGRES_TUPLES_CHUNK
            && status != PGRES_TUPLES_OK && status != PGRES_COMMAND_OK)
            error = data;
        else
            PQclear(data);
    }
    return state->finish_busy(error);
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

result<row_view> cursor::chunk_row()
{
    auto row = current_->row(chunk_->index);
    if (row)
        row->position_ = &chunk_->index;
    return row;
}

// An available result (including a server error) belongs to PQgetResult.
// If the budget expires, let that same call block normally. Measure elapsed
// time so even the largest microsecond budget cannot overflow a deadline.
static bool wait_for_chunk(PGconn* db, std::chrono::microseconds budget)
{
    using namespace std::chrono;
    if (!PQisBusy(db))
        return true;
    const auto start = steady_clock::now();
    auto next_check = start;
    for (auto now = start; duration_cast<microseconds>(now - start) < budget; now = steady_clock::now()) {
        // Space out empty reads instead of issuing a syscall on every spin.
        if (now < next_check)
            continue;
        if (!PQconsumeInput(db))
            return false;
        if (!PQisBusy(db))
            break;
        next_check = now + microseconds{2};
    }
    return true;
}

result<std::optional<row_view>> next_row(cursor& stream)
{
    if (!stream.state_)
        return std::nullopt;
    if (stream.chunk_ && stream.chunk_->index + 1 < stream.chunk_->count) {
        ++stream.chunk_->index;
        return stream.chunk_row();
    }
    stream.current_.reset();
    auto* db = stream.state_->db.get();
    if (stream.chunk_ && stream.chunk_->count && stream.chunk_->wait.count()
        && !wait_for_chunk(db, stream.chunk_->wait)) {
        auto error = detail::native_error(db, nullptr, "next_row");
        (void)close_cursor(stream);
        return error;
    }
    auto* data = PQgetResult(db);
    if (!data)
        return detail::failure("next_row", "missing final query result");
    stream.accept(data);
    switch (PQresultStatus(data)) {
    case PGRES_SINGLE_TUPLE:
        return stream.current_->row(0);
    case PGRES_TUPLES_CHUNK:
        if (!stream.chunk_ || !stream.current_->row_count())
            return detail::failure("next_row", "invalid result chunk");
        stream.chunk_->index = 0;
        stream.chunk_->count = stream.current_->row_count();
        return stream.chunk_row();
    case PGRES_TUPLES_OK:
        if (auto closed = close_cursor(stream); !closed)
            return refql::unexpected(std::move(closed.error()));
        return std::nullopt;
    default: {
        auto error = detail::native_error(db, data, "next_row");
        (void)close_cursor(stream);
        return error;
    }
    }
}

} // namespace refql::postgres
