# Ownership and lifetimes

Keep SQLite connections and their dependents on one thread. Serialize
access to PostgreSQL sessions and their dependents, including result
destruction. A row view checks a weak lifetime token before accessing
the native owner. Concurrent destruction during that access is unsafe.
Use separate connections for independent work. The wrappers perform
blocking I/O.

| Owner or view | Lifetime contract |
|---|---|
| Connection | Move-only. Dependent resources retain connection state. Close reports active dependents. |
| Transaction guard | Move-constructible. Commit or roll back explicitly. Destruction attempts rollback. |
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

## Borrowed projections under discussion

C8 is a design question. The current `stream` already bounds how many
records the application keeps, but each decoded record still owns its
strings and byte vectors. Passing that same record by `const T&` to a
callback would leave those allocations and copies in place.

One option is an opt-in synchronous callback with a typed projection.
Reflection can map text to `std::string_view`, binary data to
`std::span<const std::byte>` and nullable columns to optional views.
Scalars can stay values. Custom codecs may need owned results. The
decoder must still validate types, encoding and ranges and distinguish
NULL from zero-length data. A view can only avoid a copy when the native
representation is already suitable.

The difficult part is what happens after access. Consider a consumer
of a hypothetical borrowed text column.

```cpp
std::string_view saved;
auto consume = [&](std::string_view text) {
    saved = text;  // Compiles. The bytes can expire after this callback.
};
```

A noncopyable row wrapper and generation checks can protect calls to the
row. Neither controls a raw view already copied out of it. SQLite may
invalidate bytes on a conversion, step, reset or finalization. PostgreSQL
keeps them in the current result, which may be released as a stream
advances. A portable contract would limit access to the callback, forbid
reentering that cursor and require an owning copy before retention or
asynchronous work. Early termination and errors must still release the
cursor and drain PostgreSQL results.

The useful experiment would compare immediate processing of large text
and blobs with owning streams, measuring allocations and elapsed time.
Include short strings, nullable values and a consumer that keeps some
rows. Server work and transfer still happen. If most consumers copy
everything to keep it, this extra lifetime contract buys little.
