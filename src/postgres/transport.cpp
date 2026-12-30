#include "transport.hpp"

#include <cerrno>
#include <system_error>

namespace refql::postgres::detail {
namespace {

// PQsocketPoll chooses the platform wait mechanism. It reports readiness
// without identifying which direction woke us. Consume any available input
// on the nonblocking connection before the next flush, even during writes.
result<void> wait_for_io(PGconn* db, bool writing, const char* operation)
{
    const int socket = PQsocket(db);
    if (socket < 0)
        return native_error(db, nullptr, operation);
    int ready;
    do {
        ready = PQsocketPoll(socket, 1, writing, -1);
    } while (ready < 0 && errno == EINTR);
    if (ready < 0) {
        const int code = errno;
        return failure(operation, "pipeline socket wait failed: " + std::generic_category().message(code));
    }
    if (!PQconsumeInput(db))
        return native_error(db, nullptr, operation);
    return {};
}

// A null separates individual commands. Only PGRES_PIPELINE_SYNC ends
// the window. Service reads even when outgoing data is still buffered.
result<void> drain_window(PGconn* db, std::span<native_result> results, const char* operation)
{
    std::size_t index = 0;
    bool sync_error = false;
    for (;;) {
        const int flushing = PQflush(db);
        if (flushing < 0)
            return native_error(db, nullptr, operation);
        if (PQisBusy(db)) {
            if (auto status = wait_for_io(db, flushing != 0, operation); !status)
                return status;
            continue;
        }

        native_result result(PQgetResult(db), PQclear);
        if (!result) {
            if (PQstatus(db) != CONNECTION_OK)
                return native_error(db, nullptr, operation);
            if (sync_error) {
                sync_error = false;
                continue;
            }
            if (index >= results.size() || !results[index])
                return failure(operation, "unexpected pipeline command boundary");
            ++index;
            continue;
        }
        auto status = PQresultStatus(result.get());
        if (status == PGRES_COPY_IN || status == PGRES_COPY_OUT || status == PGRES_COPY_BOTH)
            return failure(operation, "unexpected COPY in pipeline");
        if (status == PGRES_PIPELINE_SYNC) {
            if (index != results.size())
                return failure(operation, "incomplete pipeline results");
            return {};
        }
        // An implicit commit can fail after CommandComplete, e.g. a
        // deferred constraint. Keep that SQLSTATE and drain to ReadyForQuery.
        if (status == PGRES_FATAL_ERROR && index == results.size() && index && !sync_error) {
            sync_error = true;
            if (PQresultStatus(results.back().get()) != PGRES_FATAL_ERROR)
                results.back() = std::move(result);
            continue;
        }
        if (index >= results.size() || results[index])
            return failure(operation, "unexpected pipeline result");
        results[index] = std::move(result);
    }
}

} // namespace

result<void> pipeline_session::synchronize(std::span<native_result> first, std::span<native_result> second)
{
    auto db = state_.db.get();
    if (!PQsendPipelineSync(db))
        return native_error(db, nullptr, operation_);
    auto status = drain_window(db, first, operation_);
    if (status && !second.empty())
        status = drain_window(db, second, operation_);
    synchronized_ = status.has_value();
    return status;
}

} // namespace refql::postgres::detail
