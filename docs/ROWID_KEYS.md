# SQLite generated keys through rowids

Use `refql::sqlite::rowid_keys{}` for [bulk inserts](CRUD.md#bulk-inserts)
that need one generated key per input in a caller-owned transaction.
The driver checks the key against the live database once per execution.
This fixed cost matters for small batches. See the [measurements](ROWID_PERFORMANCE.md).

Use the default `insert_many` for autocommit or when the policy's schema
requirements do not fit. If only a count is needed,
[`insert_many(db, rows, refql::without_keys)`](CRUD.md#when-only-the-count-matters) can
group inputs into fewer statements.

## One-shot execution

This example assumes the table was created with `refql::create_table<event>`.
A failed call leaves rollback to the caller's transaction guard.

```cpp
#include <refql/sqlite.hpp>
#include <refql/crud.hpp>

struct event
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    std::string label;
};

refql::result<std::vector<std::int64_t>>
store(refql::sqlite::connection& db, std::span<const event> events)
{
    if (events.empty())
        return std::vector<std::int64_t>{};
    auto tx = db.begin_transaction();
    if (!tx)
        return refql::unexpected(std::move(tx.error()));

    auto keys = refql::insert_many(db, events, refql::sqlite::rowid_keys{});
    if (!keys)
        return keys;
    if (auto committed = tx->commit(); !committed)
        return refql::unexpected(std::move(committed.error()));
    return keys;
}
```

Empty one-shot input returns an empty vector without I/O. For non-empty
input the policy requires an explicit transaction. Deferred, immediate
and exclusive modes all work. The driver never opens a transaction or
savepoint, commits, rolls back, retries or switches to another strategy.

## Reusing a plan

```cpp
auto options = refql::policy_set{refql::sqlite::rowid_keys{}};
auto plan = refql::prepare_insert_many<event>(db, events.size(), options);
if (!plan)
    return refql::unexpected(std::move(plan.error()));

// Inside a caller-owned transaction on the same connection
auto keys = plan->execute(events);
```

Preparation accepts a positive batch size and can happen outside a
transaction. The move-only plan retains the connection through a single-row
insert statement and a metadata query. It requires the same input count
on each execution. The plan retains no reference to the options or inputs.
Both calls accept the individual option or its [singleton set](POLICIES.md).
The policy is unavailable for supplied keys, count-only operations and
PostgreSQL connections.

## What is checked

The compiler requires a generated `std::int64_t` primary key.
Each execution reads the schema of `main` within the transaction **before
writing any input**. This read establishes a snapshot. A prepared insert
can be [recompiled by SQLite](https://www.sqlite.org/c3ref/prepare.html)
after schema changes, so successful preparation cannot establish that the
key still aliases the rowid.

The target must be an ordinary, non-STRICT rowid table. The mapped key
must be the sole, visible primary key and have declared type `INTEGER`.
A separate primary-key index disqualifies a column, including the
[`INTEGER PRIMARY KEY DESC` exception](https://www.sqlite.org/lang_createtable.html#rowid).
Views, virtual tables and `WITHOUT ROWID` tables are rejected. The check
covers only rowid eligibility. Use [schema validation](VALIDATION.md)
to compare other fields, indexes and relationships.

The driver binds one input at a time and executes the same insert used for
a single count-only row, including `DEFAULT VALUES` for a key-only record.
After successful completion it requires [one direct change](https://www.sqlite.org/c3ref/changes.html)
and immediately captures [the connection's last inserted rowid](https://www.sqlite.org/c3ref/last_insert_rowid.html).
A skipped insert can leave a stale rowid, so the change check is essential.
Each key is collected individually. Gaps, duplicate payloads and inserts
made by audit triggers do not shift key associations. As with `RETURNING`,
the returned key describes the insert, before any subsequent key changes
made by an AFTER trigger.

## Failure and ownership

The owning result preserves input order and leaves input members unchanged.
**Keys remain provisional until commit.** A failure returns no partial
vector. Earlier rows may remain in the transaction. Check whether it is
still active and roll back or use a previously established savepoint.
A deferred transaction can fail to upgrade its snapshot to a writer under
contention. See [SQLite transactions](SQLITE.md) and the
[two-connection WAL test](../tests/crud/rowid.cpp).

Serialize the connection and its dependents on one thread. Keep codecs
limited to binding their values. While inserting, the driver rejects
nested preparation, statement stepping and explicit transaction control
through refql. Native handles and hooks bypass wrapper checks. Do not
reenter the session, modify its rowid state or manipulate its statements
through native calls during the operation.
