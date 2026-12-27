#include "pipeline.hpp"
#include <refql/postgres/pipeline.hpp>
#include "state.hpp"

#include <algorithm>
#include <cerrno>
#include <system_error>

namespace refql::postgres {
namespace {

using native_result = std::unique_ptr<PGresult, decltype(&PQclear)>;
constexpr auto operation = "insert_many";

refql::unexpected<error> at_input(std::size_t index, error cause)
{
    cause.operation = operation;
    cause.message = "input " + std::to_string(index) + ": " + cause.message;
    return refql::unexpected(std::move(cause));
}

result<void> check_session(PGconn* db)
{
    if (!db || PQstatus(db) != CONNECTION_OK || PQpipelineStatus(db) != PQ_PIPELINE_OFF)
        return detail::failure(operation, "connection unavailable");
    if (PQtransactionStatus(db) != PQTRANS_INTRANS)
        return detail::failure(operation, "pipelined inserts require an active, healthy transaction");
    return {};
}

// No user callbacks between the first send and the sync result. On a
// transport failure an unsynchronized session must never be reused.
class pipeline_session
{
    detail::connection_state& state_;
    bool entered_ = false;
    bool finished_ = false;
    bool synchronized_ = true;
    const int previous_mode_;

public:
    explicit pipeline_session(detail::connection_state& state)
        : state_(state), previous_mode_(PQisnonblocking(state.db.get()))
    {
        state_.busy = true;
    }

    REFQL_COPY_PROTECTOR(pipeline_session);
    REFQL_MOVE_PROTECTOR(pipeline_session);

    result<void> enter()
    {
        auto db = state_.db.get();
        if (PQsetnonblocking(db, 1) || !PQenterPipelineMode(db))
            return detail::native_error(db, nullptr, operation);
        entered_ = true;
        return {};
    }

    result<void> exchange(const char* name, std::span<const detail::arguments> args,
                          std::span<native_result> results, std::size_t base,
                          std::span<const pipeline_command> commands = {});

    // Also called during exception unwinding. Never issue synchronous
    // cleanup commands on a connection with an unfinished exchange.
    bool finish(native_result& cleanup) noexcept
    {
        finished_ = true;
        auto db = state_.db.get();
        if (!synchronized_ || PQstatus(db) != CONNECTION_OK || (entered_ && !PQexitPipelineMode(db))
            || PQsetnonblocking(db, previous_mode_)) {
            state_.db.reset();
            state_.busy = false;
            return false;
        }
        cleanup.reset(state_.finish_busy());
        return true;
    }

    ~pipeline_session() noexcept
    {
        if (!finished_) {
            native_result cleanup(nullptr, PQclear);
            finish(cleanup);
        }
    }
};

// PQsocketPoll chooses the platform wait mechanism. It reports readiness
// without identifying which direction woke us. Consume any available input
// on the nonblocking connection before the next flush, even during writes.
result<void> wait_for_io(PGconn* db, bool writing)
{
    const int socket = PQsocket(db);
    if (socket < 0)
        return detail::native_error(db, nullptr, operation);
    int ready;
    do {
        ready = PQsocketPoll(socket, 1, writing, -1);
    } while (ready < 0 && errno == EINTR);
    if (ready < 0) {
        const int code = errno;
        return detail::failure(operation, "pipeline socket wait failed: " + std::generic_category().message(code));
    }
    if (!PQconsumeInput(db))
        return detail::native_error(db, nullptr, operation);
    return {};
}

// A null separates individual commands. Only PGRES_PIPELINE_SYNC ends
// the window. Service reads even when outgoing data is still buffered.
result<void> drain_window(PGconn* db, std::span<native_result> results)
{
    std::size_t index = 0;
    for (;;) {
        const int flushing = PQflush(db);
        if (flushing < 0)
            return detail::native_error(db, nullptr, operation);
        if (PQisBusy(db)) {
            if (auto status = wait_for_io(db, flushing != 0); !status)
                return status;
            continue;
        }

        native_result result(PQgetResult(db), PQclear);
        if (!result) {
            if (PQstatus(db) != CONNECTION_OK)
                return detail::native_error(db, nullptr, operation);
            if (index >= results.size() || !results[index])
                return detail::failure(operation, "unexpected pipeline command boundary");
            ++index;
            continue;
        }
        auto status = PQresultStatus(result.get());
        if (status == PGRES_COPY_IN || status == PGRES_COPY_OUT || status == PGRES_COPY_BOTH)
            return detail::failure(operation, "unexpected COPY in pipeline");
        if (status == PGRES_PIPELINE_SYNC) {
            if (index != results.size())
                return detail::failure(operation, "incomplete pipeline results");
            return {};
        }
        if (index >= results.size() || results[index])
            return detail::failure(operation, "unexpected pipeline result");
        results[index] = std::move(result);
    }
}

result<void> pipeline_session::exchange(const char* name, std::span<const detail::arguments> args,
                                        std::span<native_result> results, std::size_t base,
                                        std::span<const pipeline_command> commands)
{
    auto db = state_.db.get();
    synchronized_ = false;
    std::size_t sent = 0;
    for (const auto& a : args) {
        int ok = name ? PQsendQueryPrepared(db, name, a.count(), a.values.data(), a.lengths.data(), a.formats.data(), 1)
                      : PQsendQueryParams(db, commands[sent].sql.c_str(), a.count(), a.types.data(), a.values.data(),
                                          a.lengths.data(), a.formats.data(), 1);
        if (!ok) {
            auto error = at_input(base + sent, detail::native_error(db, nullptr, operation).error());
            if (PQstatus(db) == CONNECTION_OK && PQsendPipelineSync(db))
                synchronized_ = drain_window(db, results.first(sent)).has_value();
            return error;
        }
        ++sent;
    }
    if (!PQsendPipelineSync(db))
        return detail::native_error(db, nullptr, operation);
    auto status = drain_window(db, results);
    synchronized_ = status.has_value();
    return status;
}

result<void> read_key(detail::connection_state& state, native_result& raw, detail::pipeline::request request)
{
    if (PQresultStatus(raw.get()) != PGRES_TUPLES_OK)
        return detail::native_error(state.db.get(), raw.get(), operation);
    auto rows = state.receive(raw.release(), operation);
    if (!rows)
        return refql::unexpected(std::move(rows.error()));
    if (rows->row_count() != 1 || rows->column_count() != 1)
        return detail::failure(operation, "expected exactly one returned key");
    auto row = rows->row(0);
    return request.read_key(*row);
}

// Accept one extended-protocol DML or read command. In particular a
// transaction boundary or a COPY exchange cannot enter the pipeline.
bool pipeline_sql(std::string_view sql)
{
    if (sql.find('\0') != sql.npos)
        return false;
    auto first = sql.find_first_not_of(" \t\r\n\f");
    if (first == sql.npos)
        return false;
    sql.remove_prefix(first);
    auto word = sql.substr(0, sql.find_first_of(" \t\r\n\f("));
    if (word.size() > 6)
        return false;
    std::string keyword(word);
    for (auto& ch : keyword)
        if (ch >= 'a' && ch <= 'z')
            ch -= 'a' - 'A';
    return keyword == "SELECT" || keyword == "INSERT" || keyword == "UPDATE" || keyword == "DELETE"
        || keyword == "MERGE" || keyword == "WITH" || keyword == "VALUES" || keyword == "TABLE";
}

} // namespace

result<std::vector<result_buffer>> execute_pipeline(connection& db, std::span<const pipeline_command> commands,
                                                      pipelined policy)
{
    if (!detail::session::available(db) || !policy.window || !check_session(db.handle()))
        return detail::failure("pipeline", "expected an available transaction and positive window");
    auto failed = [](error cause) {
        cause.operation = "pipeline";
        return refql::unexpected(std::move(cause));
    };
    for (std::size_t i = 0; i < commands.size(); ++i)
        if (!pipeline_sql(commands[i].sql))
            return detail::failure("pipeline", "unsupported statement at input " + std::to_string(i));

    std::vector<result_buffer> output;
    output.reserve(commands.size());
    if (commands.empty())
        return output;
    auto state = detail::session::state(db);
    pipeline_session session(*state);
    if (auto status = session.enter(); !status)
        return failed(std::move(status.error()));
    const auto capacity = std::min(policy.window, commands.size());
    std::vector<detail::arguments> args(capacity);
    std::vector<native_result> results;
    results.reserve(capacity);
    for (std::size_t base = 0; base < commands.size();) {
        auto group = commands.subspan(base, std::min(capacity, commands.size() - base));
        results.clear();
        for (std::size_t i = 0; i < group.size(); ++i) {
            args[i].assign(group[i].params);
            results.emplace_back(nullptr, PQclear);
        }
        auto drained = session.exchange(nullptr, std::span(args).first(group.size()), results, base, group);
        for (std::size_t i = 0; i < group.size() && results[i]; ++i) {
            auto rows = state->receive(results[i].release(), "pipeline");
            if (!rows)
                return failed(at_input(base + i, std::move(rows.error())).error());
            output.push_back(std::move(*rows));
        }
        if (!drained)
            return failed(std::move(drained.error()));
        base += group.size();
    }
    native_result cleanup(nullptr, PQclear);
    if (!session.finish(cleanup))
        return detail::failure("pipeline", "failed to restore pipeline session, connection closed");
    if (cleanup)
        return detail::native_error(db.handle(), cleanup.get(), "pipeline cleanup");
    return output;
}

result<pipelined_insert> prepare_ordered_insert(connection& db, table_metadata table,
                                              pipelined policy, ordered_use use)
{
    if (!policy.window)
        return detail::failure(operation, "pipeline window must be positive");
    if (use == ordered_use::immediate) {
        if (auto status = check_session(db.handle()); !status)
            return refql::unexpected(std::move(status.error()));
    }
    auto stmt = prepare_bulk_insert(db, table, 1);
    if (!stmt)
        return refql::unexpected(std::move(stmt.error()));
    return pipelined_insert(std::move(*stmt), policy.window);
}

result<void> execute_ordered_insert(pipelined_insert& insert, detail::pipeline::request request)
{
    return detail::pipeline::run(insert.stmt_, request, insert.window_);
}

result<void> detail::pipeline::run(prepared_statement& stmt, request batch, std::size_t window)
{
    auto state = stmt.state_;
    if (!state || state->busy || !window)
        return failure(operation, "unavailable pipeline");
    auto db = state->db.get();
    if (auto status = check_session(db); !status)
        return status;

    pipeline_session session(*state);
    if (auto status = session.enter(); !status)
        return status;

    const auto capacity = std::min(window, batch.count);
    std::vector<parameter_list> params(capacity);
    std::vector<arguments> args(capacity);
    std::vector<native_result> results;
    results.reserve(capacity);
    for (auto& list : params)
        list.reserve(stmt.parameter_count());

    for (std::size_t base = 0; base < batch.count;) {
        const auto count = std::min(capacity, batch.count - base);
        results.clear();
        for (std::size_t i = 0; i < count; ++i) {
            auto& list = params[i];
            list.clear();
            indexed_input<parameter_list> input{base + i, list};
            if (auto status = batch.write(input); !status)
                return at_input(base + i, std::move(status.error()));
            args[i].assign(list);
            if (args[i].types != stmt.types_)
                return at_input(base + i, failure(operation, "prepared parameter type mismatch").error());
            results.emplace_back(nullptr, PQclear);
        }

        if (state->pending_rollback)
            return failure(operation, "transaction guard released during binding");
        auto drained = session.exchange(stmt.name_.c_str(), std::span(args).first(count), results, base);
        // Examine in input order after draining. A skipped command must never
        // mask the first SQLSTATE, even if a later transport error occurred.
        for (std::size_t i = 0; i < count && results[i]; ++i) {
            if (auto status = read_key(*state, results[i], batch); !status)
                return at_input(base + i, std::move(status.error()));
        }
        if (!drained)
            return drained;
        base += count;
    }

    native_result cleanup(nullptr, PQclear);
    if (!session.finish(cleanup))
        return failure(operation, "failed to restore pipeline session, connection closed");
    if (cleanup)
        return native_error(db, cleanup.get(), "pipeline cleanup");
    return {};
}

} // namespace refql::postgres
