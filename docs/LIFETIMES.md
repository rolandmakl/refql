# Ownership and lifetimes

Keep SQLite connections and their dependents on one thread. Serialize
access to PostgreSQL sessions and their dependents, including result
destruction. A row view checks a weak lifetime token before accessing
the native owner. Concurrent destruction during that access is unsafe.
Use separate connections for independent work. The wrappers perform
blocking I/O.

| Owner or view | Lifetime contract |
|---|---|
| [Connection lease](CONNECTION_POOLS.md) | Move-only. A lease can outlive its pool. Escaped owning resources retire the session and retain capacity through native teardown. |
| [Async pool](ASYNC.md) | Move-only. A worker owns its connection. Submit owned inputs and return owned data. Accepted work survives dropping the future. |
| Connection | Move-only. Dependent resources retain connection state. Close reports active dependents. |
| Transaction guard | Move-constructible. Commit or roll back explicitly. Destruction attempts rollback. |
| [Savepoint](RELATIONS.md#savepoints) | Move-constructible. An unfinished mark rolls back on destruction. Ending the transaction invalidates its marks. |
| SQLite statement | Owns a prepared statement. Reset before reuse, clear retained bindings when necessary. |
| SQLite row view | Borrowed until the next step, reset, finalization or statement destruction. |
| Raw record decoder | Copyable. Tracks one layout through a weak source reference. Each decoded record owns its values. |
| Prepared bulk insert | Move-constructible. Retains the session and at most two statements. Only the synchronous call borrows input. Returns owning keys or a count. |
| [Prepared bulk lookup](CRUD.md#bulk-lookups) | Move-constructible. Retains the session and up to two statements. Execution borrows the keys and returns owning optionals. |
| [Prepared mutation](MUTATIONS.md) | Move-constructible. Owns the handle and shape. Each call borrows its query for synchronous execution. |
| [Prepared bulk update or erase](CRUD.md#bulk-updates-and-erases) | Move-constructible. Retains the session and up to two statements. Only execution borrows inputs. |
| [Binary COPY plan](BINARY_COPY.md) | Move-constructible. Retains its session and command. Each synchronous execution reserves the session through protocol cleanup. |
| Prepared CRUD operation | Move-constructible. Retains the backend session and statement. Only execution borrows each input object or key. |
| PostgreSQL prepared statement | Owns a named server statement and retains its session. |
| [SQLite rowid insert](ROWID_KEYS.md) | A move-only plan retains the insert and schema check statements. Execution borrows the input and verifies the key inside the caller’s transaction. |
| [Pipelined insert](PIPELINED_INSERTS.md) | The prepared operation copies the window size and retains one named statement. Execution borrows the input, reserves the session through cleanup and returns owning keys. |
| PostgreSQL parameter list | Owns encoded values and typed NULLs. Can be cleared after execution returns. |
| PostgreSQL result buffer | Owns all buffered rows. Can outlive the session. A row view expires with the buffer's data. |
| Raw text, byte and column name views | Copy before the backing row or result expires. Raw views cannot detect expiration. |
| Query | Owns stored runtime operands. Builders perform no I/O. |
| Eager result | Owns a vector of decoded values. References into it follow vector invalidation rules. |
| Runtime projection | The row owns its selected values. The span from `values()` and reference from `get_ref()` borrow that row. `take()` moves out one selected value. |
| Projection slot | Owns an offset and field identity. Can outlive the query and be reused with compatible rows. |
| [Dynamic batch](DYNAMIC_PROJECTIONS.md#batch-execution) | Move-only owner. Iterators, views, spans and references expire on batch move, replacement or destruction. `view.own()` copies an independent row when its values are copyable. |
| [Prepared SELECT](PREPARED_SELECT.md) | Move-constructible. Owns the handle and runtime shape. Each call borrows its query. A live stream can outlive the wrapper and blocks reuse until closed. |
| [PMR result](PMR.md) | Keep the caller-owned resource alive through the last decoder, stream and result. Async producers and consumers need synchronized access through worker shutdown. |
| [Borrowed SELECT callback](BORROWED_VIEWS.md) | The current row and all borrowed data expire on callback return. Use `refql::own` inside the callback to keep an independent copy. |
| Result set | Move-only. Owns a decoder and a single-pass cursor. The query can die after opening. |

## Stopping a stream

`next()` returns an owning row inside an optional. A successful empty
optional indicates exhaustion. Selecting a nullable scalar adds another
optional inside the row. A NULL value still counts as a row.

Range iteration exposes a reference to the current checked element.
Advancing, moving or closing invalidates previous iterators and references.
Copy or move values out to retain them. A loop's `break` leaves the cursor
open. Call `close()` when finished early and check its result.

SQLite permits interleaved statements. PostgreSQL reserves the session
and drains remaining results on close, which may block. Use a query limit
to bound the requested result when possible. PostgreSQL guard rollback and
prepared statement cleanup can be deferred while the stream is active.
Exhaustion and errors close the cursor. No stream creates an implicit
transaction.

See the [streaming example](../examples/streaming/main.cpp),
[range semantics](STREAMING.md) and [PostgreSQL lifetime tests](../tests/postgres/streaming.cpp).

## Borrowed projections

[`for_each_view`](BORROWED_VIEWS.md) exposes the current native text
and BLOB bytes during a synchronous callback. The generated aggregate
can be copied, but views in the copy still borrow the same storage.

```cpp
std::string saved;
auto consume = [&](std::string_view text) {
    saved = refql::own(text);
};
```

An escaped `std::string_view` or `std::span` has no generation check.
SQLite can invalidate bytes on conversion, step, reset or finalization.
PostgreSQL invalidates a cursor row on every advance, even inside
a [chunk](STREAMING.md#postgresql-chunked-streaming). A chunk can keep
the underlying bytes allocated longer. The callback lifetime still applies.
Use owning values across callback boundaries, including for asynchronous
work. The cursor stays private and blocks reuse of the prepared statement.
PostgreSQL also reserves the session until cleanup finishes.
