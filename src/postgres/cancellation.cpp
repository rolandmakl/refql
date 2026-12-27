#include <refql/postgres/cancellation.hpp>
#include "state.hpp"

namespace refql::postgres {

void cancellation::release::operator()(PGcancelConn* handle) const noexcept
{
    PQcancelFinish(handle);
}

result<cancellation> cancellation_handle(connection& db)
{
    if (!db.handle())
        return detail::failure("cancel", "connection closed");
    auto handle = PQcancelCreate(db.handle());
    if (!handle)
        return detail::failure("cancel", "could not allocate cancellation connection");
    return cancellation(handle);
}

result<void> cancellation::cancel()
{
    auto handle = std::move(handle_);
    if (!handle)
        return detail::failure("cancel", "cancellation handle already consumed");
    if (!PQcancelBlocking(handle.get()))
        return detail::failure("cancel", PQcancelErrorMessage(handle.get()));
    return {};
}

result<result_buffer> execute_cancellable(connection& db, std::string_view sql, std::stop_token token,
                                          const parameter_list& parameters)
{
    if (!detail::session::available(db) || sql.empty() || sql.find('\0') != sql.npos)
        return detail::failure("execute_cancellable", "unavailable connection or invalid SQL");
    if (token.stop_requested())
        return detail::failure("execute_cancellable", "stop requested before dispatch");
    if (!token.stop_possible())
        return db.execute(sql, parameters);

    auto raw = db.handle();
    std::unique_ptr<PGcancelConn, decltype(&PQcancelFinish)> cancel(PQcancelCreate(raw), PQcancelFinish);
    if (!cancel)
        return detail::failure("execute_cancellable", "could not allocate cancellation connection");
    detail::arguments args(parameters);
    if (!PQsendQueryParams(raw, std::string(sql).c_str(), args.count(), args.types.data(), args.values.data(),
                           args.lengths.data(), args.formats.data(), 1))
        return detail::native_error(raw, nullptr, "execute_cancellable");

    // Register after sending, including a stop requested while sending. The
    // callback touches only PGcancelConn. Its destructor joins any in-flight
    // request before the caller can start another command on this session.
    PGresult* result;
    {
        std::stop_callback stop(token, [&]() noexcept { PQcancelBlocking(cancel.get()); });
        result = PQgetResult(raw);
    }
    if (result) {
        auto status = PQresultStatus(result);
        // As with execute(), receive closes a session left in COPY mode.
        if (status != PGRES_COPY_IN && status != PGRES_COPY_OUT && status != PGRES_COPY_BOTH) {
            // The extended protocol accepts one statement. Preserve a late error.
            while (auto next = PQgetResult(raw)) {
                PQclear(result);
                result = next;
            }
        }
    }
    return detail::session::state(db)->receive(result, "execute_cancellable");
}

} // namespace refql::postgres
