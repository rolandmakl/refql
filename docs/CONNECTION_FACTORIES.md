# Connection factories

Use a factory when several callers need independent synchronous sessions.
A [bounded pool](CONNECTION_POOLS.md) can reuse sessions from the factory.
The factory owns the opening arguments. Constructing or copying one performs
no database I/O. Both `open()` and `operator()()` open a fresh connection
and return `refql::result<connection>`.

```cpp
#include <refql/sqlite.hpp>

refql::result<refql::sqlite::connection> open_reader(std::string_view path)
{
    refql::sqlite::connection_factory readers{path, {
        .access = refql::sqlite::access_mode::read_only,
        .busy_timeout = std::chrono::milliseconds{250}
    }};
    return readers();
}
```

Copies share immutable configuration. A moved-from factory returns an
error on open. Concurrent calls are independent on a thread-safe driver.
Keep each SQLite connection and its dependents on the thread that opened
it. Serialize access to each PostgreSQL session. Callers remain responsible
for database locking and transaction boundaries.

## Opening another session

`db.factory()` returns an owning factory in a result. It remains usable
after closing or moving `db`. Calling `db.reopen()` directly opens a second
connection from that configuration. The original session stays open, even
on failure. Transactions, prepared statements, callbacks, temporary tables
and changes to session settings stay with the original session. Closed or
moved-from connections reject both calls.

**SQLite** retains the original path, URI handling, access mode and busy
timeout for file-backed databases. The one-argument form keeps the same
fallback behavior as `connection::open(path)`. The explicit options form
checks writable access when requested. Use an absolute path if the working
directory can change. A factory can open `:memory:` repeatedly, creating a
private database each time. Connections with a temporary or in-memory main
database cannot supply a factory. This includes named memory URIs and
deserialized images. A reserved backup destination cannot supply one either.

**PostgreSQL** retains opening arguments only when explicitly opened through
a factory. Ordinary `connection::open(...)` calls keep their existing behavior
and return an error from `factory()` or `reopen()`. A factory accepts either
`postgres::open_options` or a conninfo string with an optional schema.

```cpp
#include <refql/postgres.hpp>

refql::result<refql::postgres::connection> open_worker(std::string_view conninfo)
{
    refql::postgres::connection_factory workers{conninfo, "sales"};
    return workers.open();
}
```

Treat copies and sessions from a PostgreSQL factory as sensitive. Explicit
passwords or conninfo remain in memory until the last owner of the
configuration is destroyed. For rotating secrets, use a custom factory that
fetches credentials at each open. Unspecified libpq options can depend on
the environment at the time of each call.

## Local reuse checks

Under exclusive access, call `inspect_session(db)` unqualified so argument-dependent
lookup finds the backend implementation. It reports one `refql::session_status`.
`refql::pool_reusable(db)` tests for `idle`. Both calls are local and synchronous.

- Both drivers reject closed sessions, reservations, unfinished transactions,
  pending cleanup, tracked callbacks and outstanding session resources.
- SQLite also checks native statements and implicit transactions. Registering
  functions, collations, modules or loading an extension through refql keeps
  the session ineligible for the rest of its lifetime.
- PostgreSQL checks the local libpq connection and transaction state, including
  failed transactions, pipeline and nonblocking modes. A buffered result owns
  its data independently and can outlive an idle connection.

An idle result cannot guarantee server reachability or clean session settings.
These calls do not issue SQL, reset settings, undo arbitrary native-handle
changes, retry work or reserve the connection.

## Custom factories

`<refql/connection_factory.hpp>` provides the C++20 `refql::connection_factory<F>`
concept and `refql::factory_connection_t<F>` alias. A const callable must return
`refql::result<C>` for a move-constructible session with `close()` returning
`refql::result<void>`. A lambda can satisfy this contract. The compiler checks
the signature. Each implementation must supply independent sessions and
synchronize its own shared state. See the [standalone test](../tests/cpp/connection_factory.cpp).
