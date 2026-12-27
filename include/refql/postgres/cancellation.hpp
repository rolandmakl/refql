#ifndef REFQL_POSTGRES_CANCELLATION_H
#define REFQL_POSTGRES_CANCELLATION_H

#include <stop_token>
#include <refql/postgres/connection.hpp>

struct pg_cancel_conn;

namespace refql::postgres {

/// One-shot libpq cancellation connection. Transfer ownership to the
/// requesting thread and synchronize it before reusing the original session.
class cancellation
{
    struct release { void operator()(pg_cancel_conn*) const noexcept; };
    std::unique_ptr<pg_cancel_conn, release> handle_;
    explicit cancellation(pg_cancel_conn* handle) : handle_(handle) {}
    friend result<cancellation> cancellation_handle(connection&);

public:
    REFQL_COPY_PROTECTOR(cancellation);
    REFQL_MOVE_DEFAULT(cancellation);
    [[nodiscard]] result<void> cancel();
};

[[nodiscard]] result<cancellation> cancellation_handle(connection&);

/// Execute one buffered command. Cancellation is cooperative and best effort.
[[nodiscard]] result<result_buffer> execute_cancellable(connection&, std::string_view, std::stop_token,
                                                         const parameter_list& = {});

} // namespace refql::postgres

#endif // REFQL_POSTGRES_CANCELLATION_H
