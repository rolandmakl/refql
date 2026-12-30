#ifndef REFQL_POSTGRES_TRANSPORT_H
#define REFQL_POSTGRES_TRANSPORT_H

#include "state.hpp"

#include <span>

namespace refql::postgres::detail {

using native_result = std::unique_ptr<PGresult, decltype(&PQclear)>;

// No user callbacks between the first send and the sync result. On a
// transport failure an unsynchronized session must never be reused.
class pipeline_session
{
    connection_state& state_;
    const char* operation_;
    bool entered_ = false;
    bool finished_ = false;
    bool synchronized_ = true;
    const int previous_mode_;

public:
    pipeline_session(connection_state& state, const char* operation)
        : state_(state), operation_(operation), previous_mode_(PQisnonblocking(state.db.get()))
    {
        state_.busy = true;
    }

    REFQL_COPY_PROTECTOR(pipeline_session);
    REFQL_MOVE_PROTECTOR(pipeline_session);

    result<void> enter()
    {
        auto db = state_.db.get();
        if (PQpipelineStatus(db) != PQ_PIPELINE_OFF || PQtransactionStatus(db) == PQTRANS_ACTIVE)
            return failure(operation_, "connection already processing commands");
        if (PQsetnonblocking(db, 1) || !PQenterPipelineMode(db))
            return native_error(db, nullptr, operation_);
        entered_ = true;
        return {};
    }

    // From here until the last sync is drained, failure poisons the session.
    PGconn* start() noexcept
    {
        synchronized_ = false;
        return state_.db.get();
    }

    // An optional second window follows an already queued sync boundary.
    result<void> synchronize(std::span<native_result> first, std::span<native_result> second = {});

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

} // namespace refql::postgres::detail

#endif // REFQL_POSTGRES_TRANSPORT_H
