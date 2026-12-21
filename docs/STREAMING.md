# Lazy result sets (M7c)

Use `refql::stream(db, query)` to read rows incrementally. Both SELECT
builders support full entities, [typed projections](PROJECTIONS.md)
and [runtime-selected projections](DYNAMIC_PROJECTIONS.md). Use
`refql::execute(db, query)` to collect the complete result in a vector.

Link `refql::sqlite_mapping` for SQLite. This example checks both opening
and iteration errors. The query object can go out of scope immediately.

```cpp
#include <refql/query.hpp>
#include <refql/sqlite.hpp>

#include <iostream>
#include <string>

struct player
{
    int id;
    std::string name;
};

refql::result<void> print_first(refql::sqlite::connection& db)
{
    using refql::field;
    auto rows = refql::stream(db, refql::select<player>()
        .where(field<^^player::id> > 0)
        .order_by(field<^^player::id>.ascending())
        .project(field<^^player::name>));
    if (!rows)
        return std::unexpected(rows.error());

    for (const auto& name : *rows) {
        if (!name)
            return std::unexpected(name.error());
        std::cout << *name << '\n';
        break;
    }
    return rows->close();
}

int main()
{
    auto db = refql::sqlite::connection::open(":memory:");
    if (!db || !refql::create_table<player>(*db))
        return 1;
    if (!db->execute("INSERT INTO player VALUES (1,'Ada'),(2,'Dan')"))
        return 1;
    auto status = print_first(*db);
    if (!status)
        std::cerr << status.error().message << '\n';
    return status ? 0 : 1;
}
```

This prints `Ada`. The loop deliberately stops early. For a known maximum,
put `.limit(n)` on the builder before projecting to let SQLite limit the work.

Use [`for_each_view`](BORROWED_VIEWS.md) for synchronous processing that
can borrow the current row's text and BLOB storage. Both paths use the
same backend cursor. A stream returns independently owned values.

## Pulling one row at a time

Opening returns a `refql::result` containing a move-only
[result set](../include/refql/result_set.hpp). Its `row_type` is the same
type that eager execution stores in the vector. Opening validates the
query, prepares a statement and binds the parameters. SQLite takes the
first step only on `next()` or `begin()`.

`rows->next()` returns `refql::result<std::optional<Row>>`. For example,
the following loop can replace the range loop in `print_first` to print
every name.

```c++
for (;;) {
    auto item = rows->next();
    if (!item)
        return std::unexpected(item.error());
    if (!*item)
        break;
    std::cout << **item << '\n';
}
```

| Outcome | Meaning |
|---|---|
| Successful populated optional | One owning decoded row |
| Successful empty optional | Exhausted, closed or moved from |
| Error | Stepping, decoding or cleanup failed |

For a nullable scalar projection, the outer optional reports row presence.
A row holding SQL NULL has an engaged outer optional and an empty inner one.

A [prepared SELECT](PREPARED_SELECT.md) also offers `prepared->stream(query)`.
The result owns its decoder and retains the resources it needs until
close. Finish one stream before executing the same operation again.

## Range and lifetime rules

- A result set is a synchronous, single-pass C++20 input range. Each
  `begin()` fetches the next unread row. Each increment fetches another.
  Dereferencing the iterator returns a reference to the current
  `refql::result<Row>` and performs no I/O.
- `next()`, a new `begin()`, increment, `close()`, moving or destroying
  the owner invalidates the previous row reference and iterator copies.
  The incremented iterator tracks the new position. While the owner still
  exists, stale iterators compare equal to the end sentinel. Never
  dereference them. Copy or move a row out to keep it. A value returned
  by `next()` already owns its contents.
- `break` leaves the result set open. Resume on the following row with
  `next()` or another loop. Standard adaptors such as `std::views::take`
  can advance the underlying iterator beyond the last element they yield.
  Use an explicit break or counted calls to `next()` when exact consumption
  matters. Stopping early leaves later errors unobserved.
- Errors during iteration appear once as a failed element. Exhaustion and
  errors release the cursor automatically. A step or decode error takes
  precedence if cleanup also fails. Once terminal, further reads report end.
- `close()` releases the cursor, reports cleanup errors and is
  idempotent. Destruction and move assignment release the old cursor by
  RAII without reporting cleanup errors. Moving transfers the remaining
  unread rows and ends the source. It never replays a row already fetched.
- The result set owns its decoder and the backend cursor. The SQLite
  statement retains connection state, so destroying the connection wrapper
  is safe. Explicit connection close reports `SQLITE_BUSY` while a cursor
  remains open. Follow the [SQLite thread and transaction rules](SQLITE.md).
  Streaming opens no transaction of its own.
- A [PostgreSQL stream](POSTGRES.md#queries-and-streams) reserves its session.
  Closing drains remaining results and may block or report a later error.

The client retains one current range element and the projection metadata.
Total client row storage is independent of the number of rows unless the
caller saves them. SQLite may still need working storage for operations
such as sorting. An open statement can retain database resources, so close
it promptly when abandoning a scan.

## Why an input range

The [C++23 generator probe](../tests/cpp/generator.cpp) exercises lazy
coroutine suspension and early exit. The pinned GCC 16.2 image supports
`std::generator`. The cursor exposes explicit stepping and checked close
directly. A small iterator shares that state and requires no separate
coroutine frame.

See the [SQLite tests](../tests/query/streaming.cpp), [independent backend
tests](../tests/query/streaming_dispatch.cpp) and [ADL contract](BACKENDS.md).
