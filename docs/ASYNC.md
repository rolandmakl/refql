# Asynchronous execution

Include `<refql/async.hpp>` and the driver header. Link the driver and
`Threads::Threads` in CMake. The optional pool uses C++20 standard threads,
futures and synchronization. Each worker opens, uses and destroys its own
blocking connection. Ordinary calls on your application's connection keep
their existing synchronous behavior.

## Guide

### When to use workers

Start with a direct call if the caller needs the answer immediately and
can afford to wait. Calling `schedule(...).get()` on the same thread adds
queueing and a thread handoff. In the [M20 measurements](BENCHMARKS.md#m20-asynchronous-execution),
a single `SELECT 1` finished sooner on a persistent connection on both
backends.

Workers help in two distinct situations. **For responsiveness**, even one
worker can keep a UI or event loop free during a long query. Submit the
job, return to the event loop and [post completion](#completion-callbacks)
back to it. **For throughput**, several workers can overlap independent
requests. Submit those requests before waiting for their results. Keep
dependent steps that must commit together in [one transaction job](#mapped-work-and-transactions).

#### SQLite

Short lookups, small updates and repeated prepared statements usually
belong on the calling thread when it can wait. SQLite runs in the
application process, so handing off a cheap operation can take longer
than executing it. For an import or a report that would stall the UI,
start with one background worker and submit the whole batch or scan as
one job. SQLite allows one writer at a time per database file. Adding
writers can increase lock contention. Try additional readers if you have
independent, substantial reads and measure them against the same file.

#### PostgreSQL

Each worker has its own server session. For example, a dashboard can
load independent panels concurrently while other sessions wait for
server processing or network replies. In the loopback benchmark, four
workers completed 32 independent queries in 0.74 ms versus 2.16 ms with
one worker. The same SQLite workload showed no benefit from four workers.
These queries read no tables. For a real workload, increase the worker
count gradually and watch throughput, slow-request latency, lock waits
and the server's connection budget.

### Choosing what to return

On either backend, consider what the caller needs to receive. For a sum
or a hash, compute it in SQL or inside the worker and return the answer.
Use [bounded streaming](#bounded-streams) when the caller can make progress
with partial results. A slow reader keeps a worker occupied until the
stream finishes or is cancelled.

### Using both paths

```cpp
#include <refql/async.hpp>
#include <refql/sqlite.hpp>

int main()
{
    refql::sqlite::connection_factory factory{"example.db"};
    auto db = factory.open();
    if (!db)
        return 1;
    auto workers = refql::async::make_pool(factory, {.workers = 2, .capacity = 32});
    if (!workers)
        return 2;

    auto done = workers->submit([](refql::sqlite::connection& worker) {
        return worker.execute("CREATE TABLE IF NOT EXISTS item(id INTEGER PRIMARY KEY)");
    });
    auto path = db->filename();
    auto status = done.get();
    return path && status ? 0 : 3;
}
```

For PostgreSQL pass a `refql::postgres::connection_factory` and use the same
submission API. You can also pass a [factory extracted from a connection](CONNECTION_FACTORIES.md#opening-another-session)
or a const callable satisfying `refql::pool_factory`. The factory must support
concurrent calls. It may retain credentials for the lifetime of the pool.
Each SQLite `:memory:` connection has a private database. Use a file when
several workers must see the same data. The SQLite build must support
concurrent use of independent connections.

## Startup and scheduling

`refql::async::make_pool(factory, options)` returns
`refql::result<refql::async::pool<C>>`. The default is one worker and 128
waiting jobs. Both limits must be positive. Construction waits for every
worker to open an idle session. On failure it stops and joins the started
workers and reports the opening error. A throwing factory propagates its
exception to the creating caller.

`submit(fn)` moves or copies the callable into a bounded FIFO queue and
returns `std::future<refql::result<T>>`. Multiple producers may submit
concurrently. Each worker takes the earliest job eligible for its session. With multiple workers
the start and completion order can vary. Running tasks do not occupy
queue capacity. By default a full queue returns a ready failure without running the
callback. Use `refql::async::error_of(error)` to check for
`refql::async::errc::queue_full` or another pool error. A moved-from pool
returns `empty_pool`. The pool never runs a rejected job on the caller.

## Operations and futures

Use `pool.schedule(fn, options)` to get a move-only `operation<T>`.
Pass a callable taking `C&`, `C&, std::stop_token`, no arguments or just a
stop token. A plain value or `void` becomes a successful `refql::result<T>`.
An existing result passes through unchanged. The callback runs synchronously
on a worker.

```cpp
namespace ra = refql::async;
std::stop_source stop;
auto pending = workers->schedule([](refql::sqlite::connection& db) {
    return db.filename();
}, {.deadline = ra::clock::now() + std::chrono::seconds(2),
    .stop = stop.get_token()});
auto path = pending.get();
```

Use `valid()`, `wait()`, `wait_for()` or `wait_until()` to observe readiness.
Waiting with a timeout leaves work running. Consume the answer once with
`get()`, `std::move(pending).future()` or `co_await std::move(pending)`.
`submit(fn, options)` retains the future interface for callbacks returning
a checked result. Dropping either handle leaves accepted work in place.

## Callback and result lifetimes

Both `void` and move-only values work. Capture inputs by value or move.
Reference captures must stay valid and synchronized through execution.
A future or operation can outlive the pool.
`future.get()` returns driver diagnostics unchanged and rethrows callback
exceptions. The same contract applies to a factory called to replace a
discarded session.

Return owned values. Direct pointers, reference wrappers, range views,
driver row views, connections, statements and transaction guards cannot
be returned. Checks also cover `std::optional` and `std::vector` elements.
The type system cannot check every member of an application object.
Keep session handles and borrowed data inside the callback, including
any references saved in captured objects.

Keep every transaction within one callback. Ordinary submissions have
no worker affinity. Prepared handles target their owning worker. A worker checks local
[reuse eligibility](CONNECTION_FACTORIES.md#local-reuse-checks) after each
job. If the callback leaves an open transaction or a non-idle connection,
the worker discards the session. A successful result becomes
`invalid_session`. An existing error or exception is preserved. The next
job attempts one fresh open before running. There is no replay of user
work. Changes to ordinary session settings and temporary tables can
persist across tasks on the same worker.

## Mapped work and transactions

Include `<refql/async/mapping.hpp>` with the C++26 mapping target. The
`refql::async` namespace offers `insert`, `find<T>`, `list<T>`, `update`,
`erase<T>`, `insert_many`, `find_many<T>`, `update_many`, `erase_many<T>`,
`execute` and `execute_batch`. Each returns an operation. Supply the pool
first and optional submission options last. Bulk functions take owning
vectors and an optional existing bulk policy before submission options.
Use `{}` for the default policy when passing submission options.

```cpp
auto inserted = ra::insert(workers, entry{0, "one"});
auto key = inserted.get();
if (key) {
    auto builder = refql::dynamic_select<entry>();
    builder.where(refql::field<^^entry::id> == *key);
    auto matches = ra::execute(workers, builder).get();
}
```

Lvalues are copied and rvalues moved at submission. Explicitly borrowed
members still require their owner. Typed and dynamic builders use the same
synchronous operations and backend dispatch on the worker. Return owning
results and keep cursors and prepared statements inside jobs.

Use `ra::with_transaction(pool, fn, options)` for a single session from
begin through commit. Insert driver transaction options before `fn` when
needed. Return a checked result from `fn(db)` or `fn(db, transaction)`,
optionally accepting a final stop token. Do synchronous work inside the
callback. The helper owns commit. Errors, exceptions and stop requests
observed before commit trigger guard rollback. A request racing commit
cannot undo it. Independent transaction jobs have no shared transaction or worker affinity.

## Cancellation and deadlines

- `submission_options::admission` defaults to `backpressure::reject`.
  `backpressure::wait` blocks the submitting thread until there is space,
  cancellation, a deadline or pool closure. Avoid blocking on a worker
  required to free that space.
- Call `operation.cancel()` or request stop on the source of the supplied
  `stop` token. A true return from `cancel()` means the request was accepted.
  Queued jobs release their slots and finish with `errc::cancelled`.
- An absolute steady-clock `deadline` covers admission, queueing and execution.
  One monitor thread starts on the first timed submission. An expiry before
  execution returns `errc::deadline_exceeded`.
- Once running, cancellation and expiry request cooperative stop. The
  callback's actual result or exception wins. Mapped operations and ordinary
  blocking calls may finish normally after a deadline. To interrupt native
  work explicitly, pass the job token to SQLite's
  [progress handler](../tests/sqlite/async.cpp) or PostgreSQL's
  [execute_cancellable](../tests/postgres/cancellation.cpp). The driver
  diagnostic remains available.

## Coroutines

```cpp
ra::task<std::string> load(ra::pool<refql::sqlite::connection>& workers)
{
    auto path = co_await workers.schedule([](auto& db) { return db.filename(); });
    if (!path)
        co_return refql::unexpected(path.error());
    co_return std::move(*path);
}
```

A C++20 `task<T>` starts immediately. Use `co_return {}` for successful
`task<void>`. Awaiting an operation yields its checked result, with
exceptions rethrown at the await point. An already-ready operation may
continue immediately. A suspended coroutine resumes inline on the thread
publishing completion, possibly a worker, cancelling thread or deadline
monitor. Keep continuations short and avoid waiting for another job there.

Dropping a task lets its body finish. Keep referenced objects alive and
pass stop tokens to individual jobs for cancellation. A task has no
independent stop source.

The result becomes available after the body and its local variables finish.
A completed task can retain the coroutine frame and its by-value parameters
until you consume, overwrite or destroy the handle. Waiting alone leaves
the handle intact. `get()`, `future()`, `co_await`, `then()` and `on_complete()`
on the task release its guard. Moving the task transfers the guard.
If you access the underlying `operation<T>` directly, the guard stays with
the original task. Release thread-affine resources explicitly inside the
body since parameter destruction can run on either thread.

This [lifetime protocol](DECISIONS.md#d114--eager-task-frame-lifetime)
protects refql tasks. Other coroutine types awaiting an operation must
manage their own suspended frames.

## Completion callbacks

Consume an operation with `std::move(op).then(fn)` to receive its checked
result once. Use `on_complete(fn)` for a ready `std::future<result<T>>` when
the callback needs to catch a job exception itself. Both return an
`operation<void>` that finishes after the callback. With `then`, an input
exception bypasses the callback and propagates through this handle. A
callback exception also propagates through the handle.

```cpp
auto done = workers->schedule([](auto& db) { return db.filename(); })
    .then([](refql::result<std::string> path) {
        if (path)
            std::cout << *path << '\n';
    }, [&events](std::function<void()> run) {
        events.post(std::move(run));
    });
```

Here `events` is an application event loop. The optional second argument
is a callable that accepts a copyable, zero-argument function. Throw to
reject delivery. If the executor destroys the function without calling it,
the handle reports `executor_stopped`. Copies share one invocation. Without
an executor, the callback runs inline on the thread publishing completion,
or the registering thread if already ready. Avoid blocking that thread.
The callback can own move-only captures. Keep borrowed captures alive
through delivery, including work posted after the pool has shut down.
Cancelling the returned handle requests cancellation of the original job.
Its callback can still observe the cancellation result.

## Prepared operations

`ra::prepare(workers, open)` invokes `open(db)` once on a worker. Return a
checked native statement or other owning plan. The result is a move-only
routing handle. Use `handle.schedule(fn)` for native work on the plan,
including SQLite stepping and resetting. A callable may also take a stop
token. The handle can outlive the pool. The pool rejects new work after shutdown.

With the mapping header, use `prepare_select`, `prepare_insert`, `prepare_update`
or `prepare_erase` with a query. Typed and dynamic queries retain their
existing shape checks. For insert, upsert or INSERT SELECT commands use
`ra::prepare_insert(workers, command)`. This includes commands with
[computed RETURNING](RELATIONAL_QUERIES.md#computed-writes). The handle
accepts a complete command on each execution.

For record CRUD use `prepare_insert<T>`, `prepare_find<T>`,
`prepare_list<T>`, `prepare_update<T>` or `prepare_erase<T>`. The four
`prepare_*_many<T>` helpers take the same fixed input count and optional
policy as synchronous preparation. Pass owning input vectors to `execute`.
Use `execute_batch` for runtime projections.

```cpp
auto lookup = ra::prepare_find<entry>(workers).get();
if (lookup) {
    auto first = lookup->execute(1);
    auto second = lookup->execute(2);
    auto a = first.get();
    auto b = second.get();
}
```

Calls on one plan use the same worker and connection in admission order.
The pool can still run other jobs there between calls. This provides
session affinity without transaction isolation. Keep a multi-step
transaction in one `with_transaction` job. Dropping the handle leaves queued
work intact. After the last use, the worker releases the plan before
closing its connection. Discarding a dirty session
invalidates its plans. Further executions report `invalid_session` without
silently preparing again.

## Bounded streams

`ra::stream(workers, query, options)` returns a move-only, single-consumer
stream. A prepared SELECT handle can replace the pool. Both builders and
their projections use the existing cursor and decoder. Optional driver
policies follow the stream options, for example
`ra::stream(workers, query, {.capacity = 8}, refql::postgres::chunked{64})`.
The driver chunk and the delivery queue have independent bounds.

```cpp
auto rows = ra::stream(workers, refql::select<entry>(), {.capacity = 8});
for (;;) {
    auto row = rows.next().get();
    if (!row)
        return refql::unexpected(row.error());
    if (!*row)
        break;
    std::cout << (**row).label << '\n';
}
```

- `next()` returns an awaitable `operation<std::optional<Row>>`. A second
  overlapping read reports `read_pending`. An empty optional means end of
  stream. Opening, admission, iteration and cleanup failures reach the
  reader. Buffered rows precede a terminal failure, delivered once.
- Capacity defaults to 32 owning rows and must be positive. The worker
  waits for space **before** pulling another row. The bound excludes the
  driver's own buffers and values already handed to the reader. A slow
  consumer occupies one worker. Avoid waiting on another job that needs
  that worker while holding an unread stream.
- Use `rows.cancel()` or destroy the stream to request early cleanup.
  `stream_options::submission` supplies the usual stop token, deadline
  and admission settings. Pool shutdown also interrupts stream producers,
  even during drain, so an abandoned full queue cannot prevent joining.
  Cursor cleanup and PostgreSQL draining can still block the worker.
- The C++20 primitive `ra::stream_from(source, open, options)` accepts
  a pool or prepared handle and a callable returning a checked cursor
  with `row_type`, `next()` and `close()`. Keep the cursor on the worker
  and return owning rows. The cursor must clean up on errors and unwinding.

## Shutdown and destruction

`shutdown()` closes admission, wakes blocked producers with `errc::closed`
and defaults to `shutdown_policy::drain`. Use `cancel_pending` to reject
waiting jobs or `cancel_all` to also request stop on running jobs. Shutdown
can invoke stop callbacks and continuations inline. Joining happens on
destruction.

Keep the pool alive and stationary during submission. Destroying the pool
on the owning thread drains accepted work and joins the workers. This can
block on database I/O or a user callback. Avoid waiting for a job from a
callback that occupies the worker required to run it. If the final pool
owner is released inside a callback, that worker cannot join itself.
It retains the queue and finishes draining on its own thread.

See [delivery and affinity tests](../tests/cpp/async_delivery.cpp), [operation tests](../tests/cpp/async_operation.cpp), [mapped examples](../tests/query/async_mapping.cpp),
the [common tests](../tests/cpp/async_pool.cpp), [SQLite tests](../tests/sqlite/async.cpp)
and [PostgreSQL tests](../tests/postgres/async.cpp).
