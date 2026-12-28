# Synchronous connection pools

Include `<refql/connection_pool.hpp>` and the driver header. The pool uses
C++20 synchronization. Link the platform's standard threading support
(`Threads::Threads` in CMake). It creates no workers or background timers.

Use a synchronous pool when the calling threads can wait for database I/O
and you want to reuse connections. If a UI thread needs to stay responsive
or you want to overlap independent requests, see
[when to use async workers](ASYNC.md#when-to-use-workers).

```cpp
#include <refql/connection_pool.hpp>
#include <refql/postgres.hpp>

using database = refql::postgres::connection;

auto open_pool(std::string_view conninfo)
{
    return refql::make_pool(refql::postgres::connection_factory{conninfo},
                            {.min_size = 1, .max_size = 4});
}

refql::result<int> worker_pid(const refql::connection_pool<database>& pool,
                              std::stop_token stop)
{
    auto lease = pool.acquire_for(std::chrono::milliseconds{250}, stop);
    if (!lease)
        return refql::unexpected(std::move(lease.error()));
    return lease->get().backend_pid();
}
```

The same API accepts a [SQLite factory](CONNECTION_FACTORIES.md), a factory
extracted from a connection, or a const callable returning an independent
session with ADL `inspect_session`. The caller can keep using a separate
ordinary connection. Pool construction takes ownership of the factory.

## Scoped work

Use `refql::with_connection(pool, fn)` when the callback can finish all
database work before returning. It receives the concrete driver connection,
so native commands and mapped operations use the same overloads as usual.

```cpp
auto server_id(const refql::connection_pool<database>& pool)
{
    return refql::with_connection(pool, [](database& db) {
        return db.backend_pid();
    });
}

auto run_update(const refql::connection_pool<database>& pool)
{
    return refql::with_transaction(pool, [](database& db) -> refql::result<void> {
        auto updated = db.execute("UPDATE inventory SET checked = TRUE WHERE checked IS NULL");
        if (!updated)
            return refql::unexpected(std::move(updated.error()));
        return {};
    });
}
```

Both helpers return the callback's `refql::result<T>`, including `void` and
move-only values. Return owned data. Direct pointer, range view, connection
and lease results are excluded at compile time. The compiler cannot detect
every borrowed member or a reference captured elsewhere. Keep those within
the callback. A final optional `std::stop_token` controls acquisition.

`with_transaction(pool, options, fn)` forwards the driver's transaction
mode or options to `begin_transaction`. Omit `options` for the driver's
default. A callback taking `(db, tx)` can call `tx.make_savepoint()`.
Leave the outer transaction to the helper. It commits only after a successful
callback and reports a failed commit instead of returning the value. The
existing guard attempts rollback on callback failure, failed commit with
an active transaction, or exception. Exceptions propagate after cleanup.
Acquisition and begin failures skip the callback.

## Statistics and shutdown

`pool.stats()` returns a synchronized `refql::pool_stats` snapshot without
database I/O. It can be read from any thread.

| Field | Meaning |
|---|---|
| `max_size`, `total` | Configured limit and current occupied slots |
| `idle`, `leased`, `pending`, `retired` | Available, checked out, opening or undergoing checkout, and awaiting disposal. These add up to `total`. |
| `waiting`, `waits` | Current blocked callers and cumulative waits |
| `opens`, `acquisitions`, `reuses` | Successful factory opens, leases delivered and deliveries of previously leased sessions |
| `discards` | Returned sessions dropped from circulation and idle sessions rejected at checkout |
| `timeouts`, `cancellations` | Cumulative timed-out and cancelled acquisitions |
| `closed` | Whether the pool accepts no further acquisitions |

`pool.shutdown()` closes admission, wakes all waiters and releases idle
sessions. It is idempotent and returns `result<void>`. New requests and
blocked waiters receive `pool_errc::closed`. A successful open or probe
finishing after shutdown cannot deliver a new lease. Driver I/O already
underway may still finish. Existing leases can finish their work, including
committing a transaction. The pool drops their sessions on return.

Shutdown does not wait for outstanding leases or join caller threads.
Keep the pool alive until all acquisition calls return. A moved-from pool
reports a closed snapshot and returns `empty_pool` from shutdown.
SQLite shutdown must run on its owner thread.

## Capacity

`make_pool` returns `result<connection_pool<C>>`. By default the first
acquisition opens a session and the pool holds at most one. Set
`0 <= min_size <= max_size` with a positive maximum. Construction opens
`min_size` sessions and releases them all on failure. This is an initial
count. After a discard the pool grows again on demand.

Acquisition takes an idle session first. Otherwise, when capacity permits,
it reserves a slot before invoking the factory outside the lock. Idle
connections, leases, retired sessions and opens in progress all count
toward the bound.
Concurrent calls may invoke the factory concurrently. A failed open
releases capacity and passes the original diagnostic to the caller.
A throwing custom factory propagates its exception after releasing the slot.

## Waiting for capacity

Every acquisition returns `result<connection_lease<C>>`. Use
`refql::pool_error_of(error)` to read an optional `refql::pool_errc`.

| Call | When all slots are occupied |
|---|---|
| `try_acquire()` | Return `exhausted` immediately |
| `acquire(stop = {})` | Wait for capacity or cancellation |
| `acquire_for(duration, stop = {})` | Wait up to the supplied duration |
| `acquire_until(deadline, stop = {})` | Wait until a `std::chrono::steady_clock` deadline |

Zero duration checks current availability. An expired wait returns
`timeout`. Invalid size limits and negative durations return
`invalid_options`. A requested stop returns `cancelled` even if an idle
session is available. The limit and cancellation apply to waiting for
a slot. Once claimed, even `try_acquire()` can spend time opening,
resetting or validating a connection. Configure driver timeouts separately. Waiters have no FIFO
guarantee. Avoid waiting on a slot that only the waiting thread can release.

## Lease ownership

A lease is move-only. Its `get()` and `operator*` return the original
connection by reference, so existing calls such as `refql::execute(*lease, query)`
work on an unwrapped lease. Use `lease->prepare(...)` for a native statement.
A move transfers ownership. Destruction or `reset()` returns the session
once. Empty leases test false and must not be dereferenced.

Keep the connection inside its lease. Finish all statements, streams,
transaction guards and other dependent objects before returning it. Local
[session inspection](CONNECTION_FACTORIES.md#local-reuse-checks) rejects
non-idle connections from factories with `invalid_session` and drops
non-idle sessions on return. Use `lease.discard()` if the next caller must
receive a different session. No operation commits a transaction automatically.

A lease can outlive its pool. Keep the pool alive and stationary during all
acquisition calls. Acquiring from a moved-from pool returns `empty_pool`.

## Checkout policies

The defaults preserve session settings, use local inspection and open new
connections on demand. Opt into additional work through `pool_options`.

```cpp
auto open_checked_pool(std::string_view conninfo)
{
    return refql::make_pool(refql::postgres::connection_factory{conninfo}, {
        .min_size = 1,
        .max_size = 4,
        .reset = refql::pool_reset_policy::backend,
        .validation = refql::pool_validation_policy::probe,
        .replacement = refql::pool_replacement_policy::replace_once
    });
}
```

| Option | Default | Other choices |
|---|---|---|
| `reset` | `none` | `backend` resets a previously leased session before handing it out again. `discard` drops every returned session. |
| `validation` | `local` | `probe` checks the database on each checkout, including the first one. |
| `replacement` | `on_demand` | `replace_once` permits one fresh open when an idle session fails checkout. |

The pool runs reset, probe and final local inspection outside the mutex.
This work runs in the acquiring call so failures have a caller to receive
them. A failed checkout retires the session. By default the caller gets
the failure and a subsequent acquisition may open another connection.
With `replace_once`, the pool keeps the slot while replacing the failed
session if no dependent remains. A failed fresh open or probe returns its
own error immediately. The pool never replays application work.

| Backend | `pool_reset(db)` | `pool_validate(db)` |
|---|---|---|
| SQLite | Re-enable foreign keys and restore the original busy timeout | Read the main schema, accepting an empty database |
| PostgreSQL | Run `DISCARD ALL` and restore UTF-8 client encoding | Execute `SELECT 1` |

SQLite's reset leaves temporary objects, attached databases and other
PRAGMAs alone. Choose `discard` for fresh connections. This also loses
private in-memory contents. PostgreSQL reset removes session-local objects
and settings. Custom initialization that must survive reset belongs in a
factory with `discard` or in application code after acquisition.

Both hooks require an idle session. Custom backends can provide either
hook through ADL with a mutable connection reference and `result<void>`.
Selecting an unsupported policy fails pool construction with `invalid_options`.

## Retirement and capacity

A statement, transaction, listener or other owning refql resource can
outlive a lease. Its connection is retired immediately and cannot be
borrowed again. The backend keeps the slot until the last owner releases
the native session. This also applies to explicit discard. Final release
wakes a waiting caller without polling. A PostgreSQL buffered result
owns independent data and holds no slot.

For a one-slot pool, returning a lease while keeping a statement alive
leaves `try_acquire()` exhausted. Destroy or close the statement before
waiting for another lease. Raw native resources borrowed through `handle()`
must be cleaned up before return. The pool tracks refql ownership only.

## Threads

SQLite pools bind to the creating thread, including pools that open lazily.
Foreign acquisition returns `wrong_thread` before invoking the factory.
A lease on a foreign thread tests false and must not be dereferenced.
If it is returned there while the pool is alive, the owner discards it
before lending another session or when destroying the pool. Keep the
pool, outstanding dependents and any lease surviving the pool on the owner
thread through destruction. Use one pool per thread and a file-backed
database to share SQLite data.

PostgreSQL callers can share a pool by reference and acquire separate
leases concurrently. Serialize all access within each lease, including
cleanup. A custom connection type can opt into owner-thread confinement
with `static constexpr bool pool_thread_affine = true`.

## Verification

The [common concurrency tests](../tests/cpp/connection_pool.cpp) exercise
eight callers contending for three sessions, cancellation and shutdown
races. [Shared driver tests](../tests/shared/pool.hpp) check savepoints,
rollback, failure during commit and exceptions. See the [pool benchmark
results](BENCHMARKS.md#m19-synchronous-pools) for both drivers.
