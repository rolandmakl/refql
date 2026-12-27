# Pipelined PostgreSQL inserts

When a batch needs its generated keys, pass `refql::postgres::pipelined{}`
to `insert_many`. Each object still gets its own prepared
`INSERT ... RETURNING` execution. PostgreSQL can receive several commands
before the client waits for their results. The call stays synchronous.

Use [ordinary bulk inserts](CRUD.md#bulk-inserts) for supplied keys,
autocommit or sequential processing of generated keys. Use
[count-only inserts](CRUD.md#when-only-the-count-matters) if the keys
are unnecessary. See the [benchmark comparison](PIPELINE_PERFORMANCE.md).

## One call

The example assumes the table already exists. The application opens and
commits the transaction. An early return leaves rollback to the guard.

```cpp
#include <refql/postgres.hpp>
#include <refql/crud.hpp>

struct event
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    std::string label;
};

refql::result<std::vector<std::int64_t>>
store(refql::postgres::connection& db, std::span<const event> events)
{
    if (events.empty())
        return std::vector<std::int64_t>{};
    auto tx = db.begin_transaction();
    if (!tx)
        return refql::unexpected(std::move(tx.error()));

    auto keys = refql::insert_many(db, events, refql::postgres::pipelined{32});
    if (!keys)
        return keys;
    if (auto status = tx->commit(); !status)
        return refql::unexpected(std::move(status.error()));
    return keys;
}
```

The same sized contiguous ranges as B1 are accepted. The one-shot call
returns an empty vector for an empty range without requiring a transaction
or doing I/O. For non-empty input, the session must already be in a healthy
explicit transaction. No transaction, savepoint, retry or commit is implicit.

The result owns its keys in input order. Key `i` comes from command `i`,
including for repeated payloads, sequence gaps and tables containing
only a generated key. Generated members in the input stay unchanged.
The keys are provisional until the caller commits successfully.

## Choosing a window

`refql::postgres::pipelined{}` allows up to 64 commands between sync points.
Use `pipelined{32}` for 32, or `pipelined{.window = width}` for a runtime
`std::size_t`. Code using the original bare `refql::postgres::pipelined`
value needs the braces now.

A [policy set](POLICIES.md) containing just this policy works with
both entry points. Other options fail overload resolution.

A window limits outstanding work independently of the batch size. A batch
of 70 with a window of 32 runs in groups of 32, 32 and 6. Scratch space
is sized for at most the batch count even if the window is larger.
Preparation and non-empty one-shot calls reject zero before database I/O.
An empty one-shot call skips policy validation.

Smaller windows reduce buffering and limit how many later inserts can
run before a key decoding failure is detected. Larger windows reduce
synchronization waits. See the [window measurements](PIPELINE_PERFORMANCE.md#window-size).

## Reusing a plan

```cpp
auto plan = refql::prepare_insert_many<event>(
    db, events.size(), refql::postgres::pipelined{.window = 32});
if (!plan)
    return refql::unexpected(std::move(plan.error()));

// During an explicit transaction on this session
auto keys = plan->execute(events);
```

Preparation accepts a positive count and can run outside a transaction.
It creates one named statement. The move-only plan retains the session,
copies the window size and requires the same count on every execution.
It borrows input only for that call. The same plan can be reused across transactions on the
same connection. A stream and a pipeline cannot share the session at
the same time. Serialize all access to the connection and its dependents.

## Failures and recovery

**Roll back the transaction or roll back to a savepoint established before
the batch if any step fails.** A failed call returns an error without a
partial key vector. The driver stops before submitting the next window.
Earlier windows might have executed.

| Failure | Effect |
|---|---|
| Invalid size, busy session, missing or aborted transaction | Execution is rejected |
| Binding or binary parameter mismatch | No command from that window is sent |
| Server error | The original SQLSTATE and native status survive skipped commands. Recover the aborted transaction before further work |
| A trigger suppresses an insert, or a key fails decoding | Other commands in the same window can already have succeeded. The transaction may still be healthy |
| Lost connection or incomplete protocol exchange | The driver discards an unrestorable session. Never retry automatically |

Row-specific messages use a zero-based input index across the whole batch.
The first failure in command order wins. The server may include sensitive
data in its diagnostic. See [error handling](ERRORS.md).

## Driver behavior

The [common layer](../include/refql/crud.hpp) selects preparation by ADL
on the connection and policy, then execution by ADL on the prepared handle.
The indexed writer restarts binding at slot one for each input. A checked
reader appends keys to one vector reserved to the input count.

The [PostgreSQL driver](../src/postgres/pipeline.cpp) uses
[libpq pipeline mode](https://www.postgresql.org/docs/17/libpq-pipeline-mode.html).
It validates the encoded window against the prepared parameter types before
sending anything in that window. It queues a sync, services reads and writes
with nonblocking libpq and [`PQsocketPoll`](https://www.postgresql.org/docs/17/libpq-connect.html#LIBPQ-PQSOCKETPOLL),
and collects one result per command through the sync point before
invoking the key reader. This bounds the number
of queued commands, while memory for their encoded values depends on payload
size. The driver restores the connection mode before deferred statement and
transaction cleanup. A sync point does not repair an aborted transaction.

See the [integration tests](../tests/postgres/pipeline.cpp) and
[non-SQL dispatch test](../tests/crud/dispatch.cpp).
