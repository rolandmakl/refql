# PostgreSQL binary COPY

Use `refql::without_keys | refql::postgres::binary_copy{}` for large
imports that only need an affected count. Both policy orders work.
A non-empty execution requires a caller-owned healthy transaction and
a blocking connection. Empty one-shot input returns zero without I/O.

```cpp
#include <refql/crud.hpp>
#include <refql/postgres.hpp>

struct event
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    std::string label;
    std::optional<int> position;
};

refql::result<std::int64_t> import_events(
    refql::postgres::connection& db, std::span<const event> events)
{
    auto tx = db.begin_transaction();
    if (!tx)
        return refql::unexpected(std::move(tx.error()));
    auto options = refql::without_keys | refql::postgres::binary_copy{};
    auto count = refql::insert_many(db, events, options);
    if (!count)
        return refql::unexpected(std::move(count.error()));
    if (auto status = tx->commit(); !status)
        return refql::unexpected(std::move(status.error()));
    return *count;
}
```

The example assumes a compatible table in `public`. The transaction guard
rolls back on early return. The reported count comes from the final COPY
command. It may be smaller than the input if a trigger skips rows. Inputs
keep their original values. To retrieve generated keys in order, use
ordinary inserts or [pipelining](PIPELINED_INSERTS.md).

## Preparation and sizing

For repeated imports of exactly `n` records, use
`refql::prepare_insert_many<event>(db, n, options)` and check its result
before calling `plan->execute(events)`. The move-only plan retains the
session, quoted command, column names and expected type OIDs. Preparation
can occur outside a transaction. It performs no server preparation.
Execution checks the count and live schema each time. The plan holds no
borrowed input after the call. A zero prepared count is invalid.

Each call issues one COPY command. The compiler rejects `batch_size`,
a missing `without_keys`, a generated-only record, an unrelated modifier
or a SQLite connection. COPY and `pipelined` share a strategy category.
[PostgreSQL pipeline mode](https://www.postgresql.org/docs/17/libpq-pipeline-mode.html)
excludes COPY. The ordinary [grouped insert](CRUD.md#choosing-a-group-size)
remains available for autocommit and statement-level grouping.

## Safety and recovery

1. The driver locks the reflected table in `ROW EXCLUSIVE` mode and
   checks the physical type OID of every bound column in the catalog.
   The lock protects the check from concurrent table replacement or type
   changes until transaction end. Binary COPY carries no per-value type
   information. A mismatched type fails before data transmission, even
   when it has the same size or byte representation. This check covers
   the written columns only. Use [schema validation](VALIDATION.md) for
   constraints, keys and nullability.
2. The common writer skips transient and generated members and binds
   supplied keys. Existing PostgreSQL codecs encode one row at a time.
   The driver writes network-order field counts and lengths, including
   the distinct NULL marker, through a 64 KiB buffer. Large fields may
   span several buffers. Memory includes the current encoded row.
3. The session is exclusive during the exchange. A local binding error
   includes the zero-based input index. A failure during transmission
   aborts COPY and drains the final response, including during exception
   unwinding. Server errors carry SQLSTATE when available. Deferred
   rollback and statement cleanup run after synchronization. A lost
   or unsynchronized connection is discarded.
4. A failed COPY can leave PostgreSQL in an aborted transaction. Roll
   back the transaction or roll back to a savepoint established before
   the call. No automatic retry or fallback occurs.

[PostgreSQL COPY FROM](https://www.postgresql.org/docs/17/sql-copy.html)
has distinct trigger, rule and row-level security restrictions. The
session needs insert and [table lock privileges](https://www.postgresql.org/docs/17/sql-lock.html).
Use parameterized inserts for tables subject to row-level security.
The raw `connection::execute` API still does not handle COPY exchanges.

See the [driver](../src/postgres/copy.cpp), [integration tests](../tests/postgres/copy.cpp)
and [measurements](BULK_WRITE_PERFORMANCE.md).
