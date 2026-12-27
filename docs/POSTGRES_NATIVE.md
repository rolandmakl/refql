# Native PostgreSQL operations

Include `<refql/postgres.hpp>` and link `refql::postgres`. Reflected query
plans also need `<refql/query.hpp>` and `refql::postgres_mapping`. The driver
uses C++20 facilities such as stop tokens alongside the existing C++23
`refql::result<T>`. These operations target [PostgreSQL 17](POSTGRES.md).
The examples use `namespace pg = refql::postgres;` and chrono literals.

## Sessions and transactions

```cpp
auto opened = pg::connection::open(pg::open_options{
    .database = "inventory", .application_name = "report", .connect_timeout = 5s
});
if (!opened)
    return std::unexpected(opened.error());
auto& db = *opened;
auto tx = db.begin_transaction({
    .isolation = pg::isolation_level::serializable,
    .access = pg::access_mode::read_only,
    .deferrable = true
});
if (!tx)
    return std::unexpected(tx.error());
if (auto r = pg::set_statement_timeout(db, 3s, pg::setting_scope::transaction); !r)
    return r;
// Read the report here. Early returns roll back the transaction.
return tx->commit();
```

`open(conninfo)` remains available for full libpq configuration. The
structured overload passes host, port, database, user, application name,
connect timeout and password separately. Empty strings and a zero connect
timeout leave libpq defaults in effect. The database is a literal name.
Keep credentials out of logs. Both overloads set UTF-8 client encoding.

The checked accessors `server_version()`, `host()`, `port()`, `database()`,
`user()`, `backend_pid()`, `ssl_in_use()` and `transaction_status()` read
libpq state without a query. String results own their data. Transaction
states are idle, active, in_transaction, failed and unknown.

`begin_transaction()` still sends plain BEGIN. Options select read committed,
repeatable read or serializable isolation and read-only or read-write
access. Omitted settings inherit server defaults. Explicit `deferrable = true`
requires serializable read-only access and can make the first snapshot
wait. Set it to false to override an enabled server default.
[Transaction semantics](https://www.postgresql.org/docs/17/sql-set-transaction.html)
and the existing savepoint and rollback rules apply.

The following `get_` and `set_` pairs each issue one SQL command.

| Setting | C++ value |
|---|---|
| `statement_timeout` | Milliseconds per statement |
| `lock_timeout` | Milliseconds per lock acquisition |
| `idle_transaction_timeout` | Milliseconds until PostgreSQL terminates an idle session inside a transaction |
| `application_name` | String, up to 63 bytes. Prefer printable ASCII |

Timeouts accept 0 through 2,147,483,647 ms. Zero disables the timeout.
The default scope is the session. A change inside a transaction is
undone on rollback. Use `setting_scope::transaction` for changes that
also expire on commit. This requires a healthy active transaction.

## Diagnostics and notices

`pg::diagnostics_of(err)` returns a pointer into an owning `refql::error`,
or null when no PostgreSQL result supplied diagnostics. Copy the data
before moving or destroying the error. Fields include severity, SQLSTATE,
message, detail, hint, context, optional one-based position and available
schema, table, column, constraint and datatype names. Treat these as
potentially sensitive. Rebuild consumers for the new error layout.

Use `is_unique_violation`, `is_foreign_key_violation`, `is_not_null_violation`,
`is_check_violation`, `is_serialization_failure`, `is_deadlock` and
`is_query_canceled` to classify SQLSTATEs. Retry decisions belong to the
caller. A statement timeout can also produce cancellation code `57014`.

`auto guard = pg::notice_handler(db, callback)` installs a single scoped
receiver. Check the result and keep the move-only guard alive. The callback
borrows a `const pg::diagnostics&` during synchronous libpq processing.
Copy it to retain a notice. Exceptions set `guard->failed()` and stay inside
the receiver. Avoid reentering the connection, replacing a raw libpq
receiver or destroying the guard from its callback. The guard keeps the
session alive and restores the default receiver at scope exit.

## Cancellation

`pg::execute_cancellable(db, sql, stop_token, params)` buffers one statement.
The parameter list is optional. A preexisting stop skips dispatch and
returns a local error. With a stoppable token the driver sends the command,
installs a scoped callback and waits for the server result. Requesting
stop can block while libpq sends the cancellation. A late or unsuccessful
request may still leave a successful command. Inspect the returned result.
Roll back an aborted transaction or recover through a savepoint.

For other operations create `pg::cancellation_handle(db)` before starting
work. Move the resulting one-shot handle to the requesting thread.
`cancel()` reports [request dispatch](https://www.postgresql.org/docs/17/libpq-cancel.html).
It uses an independent libpq connection. Synchronize with that thread
before reusing or closing the original session. Never use the original
connection concurrently. No background thread, automatic retry or
automatic rollback is added.

## Notifications

```cpp
auto sub = pg::listen(receiver, "changes");
if (!sub)
    return std::unexpected(sub.error());
if (auto sent = pg::notify(sender, "changes", "item 42"); !sent)
    return sent;
auto message = sub->wait(2s);
if (!message)
    return std::unexpected(message.error());
if (*message) {
    const auto& event = **message;
    // Read event.channel, event.payload and event.sender_pid.
}
return sub->close();
```

Use a dedicated idle connection. Opening checks for existing subscriptions
and executes LISTEN. The move-only listener reserves the session, including
across a connection wrapper move. Keep raw SQL and native handles off the
reserved connection. Channels are quoted and limited to 1–63 bytes.
`notify` binds channel and payload on a separate session. Delivery follows
[PostgreSQL commit and rollback rules](https://www.postgresql.org/docs/17/sql-notify.html).

`poll()` checks immediately. `wait(milliseconds)` uses libpq socket readiness.
A successful empty optional means no message arrived. A delivered message
owns its strings. Explicit `close()` reports UNLISTEN errors and discards
queued notifications. Destruction performs the same cleanup best effort.
A failed unsubscribe closes the session to prevent accidental reuse.

## Query plans

```cpp
auto text = pg::explain(db, query);
auto json = pg::explain_analyze(db, query, {
    .buffers = true, .format = pg::explain_format::json
});
```

Both return an owning string. Pass a typed or dynamic read, or one trusted
SQL statement with an optional parameter list after the options, as in
`pg::explain(db, "SELECT $1::integer", {}, params)`. Mapped reads use their
usual validation, SQL and operand order. Plain EXPLAIN plans the statement.
**EXPLAIN ANALYZE executes it, including writes and other side effects.**
Buffer statistics require ANALYZE. No implicit transaction is opened.
See [PostgreSQL EXPLAIN](https://www.postgresql.org/docs/17/sql-explain.html)
and the [integration tests](../tests/postgres/explain.cpp).

## Native values

The driver and mapping targets share [binary codecs](../include/refql/postgres/types.hpp).
The existing whole-second and ordinary string mappings remain available.
Use `std::optional<T>` for a nullable field or parameter.

| C++ value | PostgreSQL representation and limits |
|---|---|
| `pg::uuid` | 16 bytes. `uuid::parse` accepts canonical hyphenated text and `to_string()` returns lowercase text |
| `pg::json`, `pg::jsonb` | Owning JSON text. PostgreSQL validates the document and can normalize JSONB |
| `pg::numeric` | Finite fixed-point decimal string with sign and fractional scale. No exponent or rounding through floating point |
| `pg::date` | `std::chrono::sys_days`, finite dates |
| `pg::time_of_day` | Microseconds from midnight through 24:00 inclusive |
| `pg::timestamp` | Local time in microseconds, without a time zone |
| `pg::timestamptz` | UTC instant in microseconds, within the intersection of chrono and PostgreSQL ranges |
| `pg::interval` | Separate months, days and microseconds |
| `pg::array<T>` | One-dimensional, one-based array with `std::vector<std::optional<T>> values`. Empty arrays, NULL elements and SQL NULL arrays are distinct |

The type wrappers are ordinary C++ values. Equality of JSON and numeric
wrappers compares their text. The database may return a different spelling.
See [native type tests](../tests/postgres/native_types.cpp) for reflected
round trips and malformed or unsupported values.

## Schema selection and stored routines

```cpp
auto opened = pg::connection::open(conninfo, "reporting");
if (!opened)
    return std::unexpected(opened.error());
auto& db = *opened;
auto amount = pg::call_scalar<int>(db, {"abs", "pg_catalog"}, -42);
```

The mapping schema defaults to `public` and is fixed at open. The structured
overload accepts `open_options::schema`. The setting qualifies generated
tables, foreign keys, views, queries, bulk operations and catalog lookups.
It leaves `search_path` alone. Raw SQL still follows PostgreSQL name
resolution. `schema()` and `schema_prefix()` borrow their strings from the
session. `create_schema` and `drop_schema` are explicit, with no cascade.
Opening a connection does not require the schema to exist.

Native operations take `pg::object_name{"object", "schema"}`. Omitting the
second member uses the connection schema. `qualified_name` validates and
quotes each component separately. A dot in a component remains literal.

`parameters(args...)` builds a checked, owning parameter list.
`call_procedure(db, name, params)` uses CALL and returns a result buffer
including any output row. Supply arguments in PostgreSQL order, including
typed NULLs where the signature requires them. `call_function` returns the
buffer from SELECT * FROM the function. `call_scalar<T>` checks for
exactly one cell. `call_rows<Record>` uses the reflected record decoder.
The last two accept individual typed arguments. Application SQL defines
routines and controls their privileges.

## Streaming COPY

`copy_from(db, name, source, options)` imports from STDIN inside an explicit
healthy transaction. The source returns `result<std::optional<std::string>>`
and an empty optional signals EOF. A source error aborts the transfer.
`copy_to(db, name, sink, options)` exports to STDOUT. The sink receives
a borrowed `std::string_view` and returns `result<void>`. Copy the bytes
before returning if they must outlive the callback.

```cpp
auto rows = pg::copy_to(db, {"sales"}, [&](std::string_view bytes) -> refql::result<void> {
    output.append(bytes);
    return {};
}, {.format = pg::copy_format::csv, .header = true, .columns = {"id", "amount"}});
```

Both return the server row count. The default is text, all COPY-eligible
columns in server order and no header. CSV and binary formats are explicit.
Binary transfers include the PostgreSQL binary framing. A header row is
invalid in binary mode. Chunks can contain zeroes or partial records.
The `copy_to<T>` and `copy_from<T>` overloads resolve the table name only.
Use [binary bulk inserts](BINARY_COPY.md) for checked C++ record encoding.

The connection stays reserved during callbacks. Early export termination
can block while the driver drains remaining output. A failed import can
abort the transaction. Recover by rollback or a preexisting savepoint.
See [libpq COPY](https://www.postgresql.org/docs/17/libpq-copy.html) and
[transfer tests](../tests/postgres/transfer.cpp).

## Advisory locks and large objects

`advisory_lock` waits, and `try_advisory_lock` reports contention as a
successful false result. Both default to exclusive transaction locks
and require a healthy transaction in that mode. Use an int64 key or
`lock_pair{first, second}` for PostgreSQL's separate two-int32 key space.
Choose `lock_mode::shared` for readers. With `lock_scope::session`, match
every acquisition with `advisory_unlock(db, key, mode)` before returning
a session to a pool. Session locks survive transaction rollback.
See [PostgreSQL advisory locks](https://www.postgresql.org/docs/17/functions-admin.html#FUNCTIONS-ADVISORY-LOCKS).

`create_large_object(db)` returns a persistent object ID. Open it with
`open_large_object(db, id, object_access::read_write)` or use the default
read mode. The move-only descriptor reserves the session in a healthy
transaction. Use `read` and `write` with byte spans and check the returned
byte counts. Zero bytes read indicates EOF for a nonempty destination.
`seek`, `tell` and `truncate` use 64-bit offsets. Explicit `close()` reports
errors and releases the session. Destruction closes best effort.
Finish the descriptor before committing or rolling back. If the transaction
guard dies first, further I/O fails and rollback runs on descriptor cleanup.
Only `unlink_large_object(db, id)` requests deletion. See the
[large object interface](https://www.postgresql.org/docs/17/lo-interfaces.html)
and [resource tests](../tests/postgres/resources.cpp).

## Materialized views

`create_materialized_view(db, name, query, with_data)` accepts one trusted
SELECT string or a parameter-free typed or dynamic read. A named projection
onto a `sql_view` record also supports `create_materialized_view(db, query)`.
The default populates the view immediately. With data disabled, refresh
before reading. Ordinary view inspection and validation include materialized
views. `materialized_views(db)` lists population and index flags.

Use `refresh_materialized_view<View>(db)` or the explicit name overload.
Concurrent refresh requires a populated view and a suitable unique index.
It cannot be combined with `with_data = false`. Refresh is explicit even
after writes to a source table. Use `drop_materialized_view<View>(db)` or
the name overload for removal. See [PostgreSQL refresh requirements](https://www.postgresql.org/docs/17/sql-refreshmaterializedview.html).

## Maintenance and extensions

`analyze`, `vacuum` and `reindex_table` accept a table name or a reflected
table type. `reindex_index` takes the index name. Vacuum options include
analyze, full and freeze, all off by default. [VACUUM](https://www.postgresql.org/docs/17/sql-vacuum.html)
and [concurrent REINDEX](https://www.postgresql.org/docs/17/sql-reindex.html)
require an idle connection. PostgreSQL enforces privileges and lock rules.

`extensions(db)` lists available and installed extensions with optional
default and installed versions. Use `create_extension(db, name, schema)`,
`update_extension(db, name)` or `drop_extension(db, name)` deliberately.
The optional installation schema follows the server default when omitted.
Only install trusted server extensions in trusted schemas. Review the
[server's installation guidance](https://www.postgresql.org/docs/17/sql-createextension.html)
and [object tests](../tests/postgres/objects.cpp).

## General pipelines

```cpp
auto params = pg::parameters(42);
if (!params)
    return std::unexpected(params.error());
pg::pipeline_command commands[] = {
    {"SELECT $1::integer", std::move(*params)},
    {"SELECT current_database()::text"}
};
auto results = pg::execute_pipeline(db, commands, pg::pipelined{32});
```

Use a healthy, explicit transaction. Each command owns one parameterized
statement. Start with SELECT, INSERT, UPDATE, DELETE, MERGE, WITH, TABLE
or VALUES. Leading comments, COPY and transaction control are unsupported.
Use trusted SQL and bound operands. The default window is 64 commands.
It bounds outstanding requests. Returned result buffers collectively
retain the entire output, in input order.

Each window drains through a synchronization point. On command failure
the error retains the first failing SQLSTATE and a zero-based input index.
Later windows are skipped and partial buffers discarded. Roll back the
failed transaction or recover at a savepoint. No retry or implicit commit
occurs. An unsynchronized transport failure closes the connection.
See [libpq pipeline mode](https://www.postgresql.org/docs/17/libpq-pipeline-mode.html).
