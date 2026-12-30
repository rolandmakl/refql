# SQLite API

Include `<refql/sqlite.hpp>` and link the CMake target `refql::sqlite`.
The driver uses C++20 and the SQLite C library. It has no reflection dependency.

See [native SQLite operations](SQLITE_NATIVE.md) for access modes, configuration,
backup, incremental BLOBs, diagnostics, callbacks and optional extensions.

Since M4.1, `connection::open` enables and verifies foreign-key enforcement
on each connection or returns an error. This also applies to hand-written SQL
and databases created outside refql. Use [check_foreign_keys(db)](MAINTENANCE.md#scan-foreign-keys-explicitly)
to scan existing rows explicitly.
Raw SQL or native calls can subsequently change the setting. See
[foreign keys](SCHEMA.md#foreign-keys) and [validation](VALIDATION.md).

M8b.1 also registers `refql_aggregate_input` on each connection. This
[direct-only SQLite function](https://www.sqlite.org/c3ref/create_function.html)
validates values in generated [aggregate queries](AGGREGATES.md). It
has no external state. For arithmetic the driver registers direct-only
checks such as `refql_i32` and `refql_divisor_i32` and retains
`refql_checked` for existing SQL. Keep the
`refql_` prefix reserved when registering functions through the native handle.

See [M2 value codecs](CODECS.md) for typed binding and owning reads.

For generated keys in an explicit transaction, [rowid inserts](ROWID_KEYS.md)
can reduce bulk write costs. The default operations keep using `RETURNING`.

## A prepared statement and a transaction

```cpp
#include <refql/sqlite.hpp>
#include <iostream>

refql::result<void> add_note(refql::sqlite::connection& db, std::string_view text)
{
    auto tx = db.begin_transaction();
    if (!tx)
        return refql::unexpected(tx.error());

    auto insert = db.prepare("INSERT INTO notes(body) VALUES (?)");
    if (!insert)
        return refql::unexpected(insert.error());

    return insert->bind(1, text)
        .and_then([&] { return insert->execute(); })
        .and_then([&] { return tx->commit(); });
}

refql::result<void> run()
{
    auto db = refql::sqlite::connection::open(":memory:");
    if (!db)
        return refql::unexpected(db.error());

    if (auto created = db->execute("CREATE TABLE notes(body TEXT)"); !created)
        return created;
    if (auto added = add_note(*db, "It's a bound value"); !added)
        return added;

    auto query = db->prepare("SELECT body FROM notes");
    if (!query)
        return refql::unexpected(query.error());

    for (;;) {
        auto row = query->step();
        if (!row)
            return refql::unexpected(row.error());
        if (!row->has_value())
            return {};
        auto text = row->value().text(0);
        if (!text)
            return refql::unexpected(text.error());
        std::cout << *text << '\n';
    }
}

int main()
{
    if (auto result = run(); !result) {
        const auto& error = result.error();
        std::cerr << error.operation << " (" << error.extended_code << ") "
                  << error.message << '\n';
        return 1;
    }
}
```

`refql::result<T>` aliases `refql::expected<T, refql::error>`. Each `and_then`
runs its callback only on success. A bind or execution failure skips commit,
and leaving the function destroys the uncommitted guard. All database work
happens at runtime. The compiler checks the callback signatures and return
types. The SQL itself is checked by SQLite when prepared and executed.

## Ownership and errors

- Keep a connection and all its dependents on one thread. Connections and
  statements are move-only. Moving transfers ownership. Move assignment
  releases the old destination, like destruction. A moved-from owner has a
  null handle. Using it for database work returns an error.
- Statements, transaction guards, backups, BLOBs and subscriptions retain the connection state. Destroying
  the connection wrapper lets them finish. Explicit `close()` reports
  `SQLITE_BUSY` while they remain and leaves the connection usable.
- A statement owns its SQLite VM. `finalize()` releases it even if it reports
  an earlier execution error. Repeated close or finalize is harmless.
  Destructors never throw. Use explicit operations to observe cleanup errors.
- Errors own the operation name, message, primary `code` and `extended_code`.
  Wrapper validation uses SQLite codes such as `SQLITE_RANGE` and
  `SQLITE_MISMATCH`. Native diagnostics may include data from SQL. C++
  allocation failures may throw. There are no automatic application retries.
- `handle()` returns a borrowed pointer. Include `<sqlite3.h>` to use
  it. Never close or finalize managed handles, change the wrapper's execution
  state, or invalidate live views through native calls.

## Statements and values

- `open()` uses SQLite's UTF-8 read/write-or-create API. Pass `:memory:` for
  an in-memory database. Paths and SQL must be free of embedded NULs.
- `prepare()` accepts one SQL statement. Only whitespace may follow a terminating
  semicolon. Use `execute()` for statements with no result columns. Use `step()`
  for queries and statements with `RETURNING`. Consume through completion to
  detect late errors. Raw SQL is trusted input. Bind runtime values.
- Parameter indices start at **1**. Bind only before the first step or after
  reset. Integers must fit in signed 64 bits. Bind finite doubles, UTF-8 text,
  byte spans or `nullptr` for SQL NULL. Use a sized string or string view for
  embedded NULs. A C string ends at the first NUL and must be non-null.
  SQLite copies text and blob data during bind. Empty text and blobs stay distinct
  from NULL. Unbound parameters are NULL.
- `step()` returns an error, a current row, or an empty optional for completion.
  After completion or a step error, call `reset()` before reuse. It retains
  bindings and may report the prior execution error even though the VM was
  reset. `clear_bindings()` sets all parameters to NULL on a ready statement.
- Column indices start at **0**. The integer, real, text and blob accessors
  require an exact storage class. SQLite affinity rules still apply when writing.
  For nullable columns, `nullable_integer()`, `nullable_real()`, `nullable_text()`
  and `nullable_blob()` return a checked optional in one read. SQL NULL gives
  an empty optional. Empty text and zero-byte BLOBs give engaged optionals.
  Use `column_type()` or `is_null()` when only the type or presence matters.
- A `row_view` checks that the statement and row are still current. The next
  step, reset, finalization or statement destruction invalidates it. Moving
  the owner preserves the row. Borrowed column names, text and byte spans
  cannot detect expiration. Copy them before invalidation.

## Transactions

`begin_transaction()` keeps the deferred default. To choose another mode,
pass a `refql::sqlite::transaction_mode` to the same function.

| Mode | SQLite operation | When the connection requests write access |
|---|---|---|
| `deferred` | `BEGIN` | At the first write, possibly after reading |
| `immediate` | `BEGIN IMMEDIATE` | When beginning the transaction |
| `exclusive` | `BEGIN EXCLUSIVE` | At the start, also excluding other readers outside WAL mode |

An immediate or exclusive start may return `SQLITE_BUSY` before the caller
performs any work. The driver adds no retry loop. SQLite treats exclusive
and immediate identically in WAL mode. See [SQLite transaction semantics](https://www.sqlite.org/lang_transaction.html)
and the [two-connection tests](../tests/sqlite/transaction.cpp).

Commit or roll back explicitly.
The guard is move-constructible. Only the current owner attempts rollback on
scope exit, including exception unwinding. Destructor rollback is best effort.
If a rollback fails, check the connection state before further use.

A failed commit may leave the guard active. Check `active()` and roll back
or let the guard do so. SQLite can end a transaction itself after an error.
Stop the batch immediately on failure to avoid issuing later writes in
autocommit mode. Release the guard before starting another transaction.
Nested guards are rejected. Do not mix manual transaction control with a guard.

See the [integration tests](../tests/sqlite/) for reuse, invalidation, rollback
and file persistence examples.
