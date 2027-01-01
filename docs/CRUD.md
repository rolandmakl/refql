# Automatic CRUD (M5)

Link `refql::sqlite_mapping` and include `<refql/crud.hpp>` and
`<refql/sqlite.hpp>`. The [standalone example](../examples/basic/main.cpp)
creates a table, inserts a note, loads and edits it, lists the result and
erases it. Build it from the repository root in the GCC 16.2 container.

```sh
cmake -S examples/basic -B /tmp/basic -G Ninja
cmake --build /tmp/basic
/tmp/basic/basic
```

The SQLite backend requires SQLite 3.37 or newer for schema inspection
and 64-bit change counts. Existing callers can still use
`refql::sqlite::create_table` and `refql::sqlite::validate_table` through the
SQLite schema header.

## Entity and key

```cpp
struct note
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id{};
    std::string text;
};

static_assert(std::same_as<refql::key_type_t<note>, std::int64_t>);
```

A `refql::crud_entity` has one persisted primary key. A
[composite primary key](COMPOSITE_KEYS.md) uses an owning key value in
the same CRUD calls. SQLite additionally
requires a [mappable record](MAPPING.md). A keyless record remains usable
for raw mapping and schema operations. A key-only entity supports all
operations except update.

| Key annotation | INSERT | SQLite declaration for integer keys |
|---|---|---|
| `primary_key{}` | Bind the supplied key, including zero | `INT NOT NULL PRIMARY KEY` |
| `primary_key{.generated = true}` | Ignore the member and omit its column | `INTEGER NOT NULL PRIMARY KEY` |

Generated keys currently require `std::int64_t`. Caller-supplied keys may
also use other supported types, including strings. By default,
`insert` and `insert_many` use
[RETURNING](https://www.sqlite.org/lang_returning.html) for the inserted key
and check statement completion. An insert yielding no row is an error.
A generated key alone uses `DEFAULT VALUES`. The default SQLite
[rowid allocator](https://www.sqlite.org/autoinc.html) allows reuse of IDs.
There is no AUTOINCREMENT or guarantee of contiguous values.

## Operations

Single-record functions in `refql` borrow the connection for one synchronous
execution. SQLite prepares one statement per call. PostgreSQL sends the
SQL with its bound parameters. Each
`result<T>` carries either an owning value or an error. For example, after
creating the table with `refql::create_table<note>(db)` the caller can use

```cpp
auto id = refql::insert(db, note{.text = "Ada's draft"});
if (id) {
    auto found = refql::find<note>(db, *id);
    // !found means failure. An empty *found means no matching row.
}
```

| Call | Success value |
|---|---|
| `insert(db, object)` | `key_type_t<T>` for either key policy. The object stays unchanged. |
| `find<T>(db, key)` | `std::optional<T>`. Multiple matches are an error. |
| `list<T>(db)` | `std::vector<T>` in unspecified order. Empty table yields an empty vector. |
| `update(db, object)` | `std::int64_t` rows affected by writing every writable non-key field for this key. |
| `erase<T>(db, key)` | `std::int64_t` rows affected by deleting this key. |

Find and erase accept the key type or an implicitly convertible argument
that supports list initialization without narrowing. For example, an
`int` may be used for a generated key. Assign the returned key explicitly
before updating a newly inserted object, or load the row with `find`.

SQLite reports [direct changes](https://www.sqlite.org/c3ref/changes.html).
A missing key normally gives zero for update and erase. A matching update
can count even when the values are unchanged. Cascades and trigger side
effects are excluded. The full count is returned even if an incompatible
schema allows multiple matches.

For a database default, use [a partial insert or explicit omission](DEFAULTS.md).
Full records supply ordinary defaulted fields. Computed columns are readable
and automatically excluded from writes, including bulk operations.

## Bulk inserts

`refql::insert_many(db, objects)` accepts a sized contiguous range such as a
vector, array or span. It borrows the objects synchronously and returns
`refql::result<std::vector<refql::key_type_t<T>>>`. The keys correspond to
the input order. Empty input succeeds without touching the database.

```cpp
struct part
{
    [[=refql::primary_key{}]] int id;
    std::string name;
};

refql::result<std::vector<int>> store_parts(auto& db, std::span<const part> parts)
{
    auto tx = db.begin_transaction();
    if (!tx)
        return refql::unexpected(std::move(tx.error()));
    auto keys = refql::insert_many(db, parts);
    if (!keys)
        return keys; // the transaction guard rolls back
    if (auto committed = tx->commit(); !committed)
        return refql::unexpected(std::move(committed.error()));
    return keys;
}
```

With supplied, equality-comparable and swappable keys, the default is
up to 128 rows per statement subject to the backend parameter limit. The writer
binds persisted values in input order. The library decodes all returned
keys and matches them to the input by value within each group. A missing,
extra or unexpected key fails the call. Equality must compare persisted
values. A trigger that replaces a supplied key can break this contract.

Generated keys and keys without the required comparison or swap operations
use one row per statement. Multiple inputs share a prepared statement.
Each returned key then belongs to exactly one input, even for identical
payloads, gaps in generated values and tables with only a generated key.
Generated members stay unchanged in the input.

On SQLite, [`refql::sqlite::rowid_keys{}`](ROWID_KEYS.md) retrieves
generated integer keys directly after each insert. It requires an explicit
transaction for non-empty batches and verifies the rowid alias on every
execution. Both one-shot and prepared operations accept the policy.

On PostgreSQL, [`refql::postgres::pipelined{}`](PIPELINED_INSERTS.md)
allows up to 64 outstanding generated-key executions by default.
Both entry points also accept a [policy set](POLICIES.md) containing
this option.
It requires a caller-owned transaction for non-empty batches. A local
failure can be detected after later commands in the same window ran.

For repeated batches of a fixed size, prepare once with
`refql::prepare_insert_many<part>(db, count)`, check the result, then call
`prepared->execute(parts)`. The positive count is the total number of
entities per call. A size mismatch fails before binding. The move-only
grouped operation retains the session and owns one full-group statement plus a
second statement when the last group is shorter. It retains no input
references after execution.

**Transaction boundaries matter.** Both entry points stop on the first
failure and return an error without a partial key vector. Earlier groups
may already have committed in autocommit mode. Even a key decoding failure
can follow a successful write. Wrap the call in an explicit transaction for
all-or-nothing behavior, as in the example. Follow the backend's transaction
recovery rules before reusing a handle after failure.

See the [shared tests](../tests/shared/bulk.hpp) and [measurements](BULK_AND_DECODING.md).

### When only the count matters

`refql::insert_many(db, objects, refql::without_keys)` returns
`refql::result<std::int64_t>`. It takes the same sized contiguous ranges
of keyed entities as `insert_many`. Supplied keys are still bound,
generated keys are omitted and the input stays unchanged. An empty range
returns zero without touching the connection.

```cpp
auto inserted = refql::insert_many(db, parts, refql::without_keys);
if (!inserted)
    return refql::unexpected(std::move(inserted.error()));
// *inserted is the sum of the database's affected row counts.
```

Both backends omit `RETURNING`. No keys are decoded or matched to inputs.
Even generated-key inserts can group up to 128 rows by default,
subject to the backend parameter limit. The limit counts only bound
columns. A table containing just a generated key uses one `DEFAULT VALUES`
execution per object. Repeated full groups reuse a statement within the call.

The count can be smaller than the input size if a trigger skips rows.
Omit `without_keys` when you need the persisted keys or their association
with individual inputs. A failure stops the call and returns an error
without a partial count. Use an explicit transaction, as above, when all
groups must commit together. See the [B2 measurements](BULK_COUNTS.md).

B5 removed the separate `insert_many_without_keys(db, rows)` function.
Pass `refql::without_keys` as the third argument to `insert_many`.
The return type, default grouping and transaction behavior stay the same.
The policy also works with `prepare_insert_many<T>`.

### Choosing a group size

`refql::batch_size` controls the maximum rows in **one statement**.
The input range or prepared count still determines the total work.
Pass a positive runtime maximum or use `batch_size{}` for automatic
sizing. Omitting the policy preserves the original statement boundaries.

| Request | Maximum rows before backend limits |
|---|---|
| Omit `batch_size` | 128 |
| `batch_size{}` on SQLite | 128 |
| `batch_size{}` on PostgreSQL | 512, reduced to fit 4,096 bound values, with a minimum of one row |
| `batch_size{n}` | The requested maximum, even when larger than the automatic preference |

Each backend also enforces its parameter limit. Returning supplied keys
requires equality and swap support for grouping and caps groups at 512
to bound the cost of matching out-of-order results. Generated or
unmatchable keys still use one statement per object when returning keys.
The compiler rejects `batch_size` in those cases. Add `without_keys`
to group these inputs when at least one column is bound. A record with
only a generated key accepts `without_keys` alone. Neither sizing nor
counting combines with SQLite rowid retrieval or PostgreSQL pipelining.

```cpp
// Supplied, comparable keys. The result holds a vector in input order.
auto keys = refql::insert_many(db, parts, refql::batch_size{});

// Count only, including for records with generated keys.
auto options = refql::without_keys | refql::batch_size{256};
auto plan = refql::prepare_insert_many<note>(db, 1000, options);
if (!plan)
    return refql::unexpected(std::move(plan.error()));
return plan->execute(notes);  // exactly 1,000 inputs
```

Either policy order works. The prepared operation resolves the width
once, owns the full and optional shorter statement, and rebinds the
provided inputs each time. With room for 256 rows per statement, the
example executes three groups of 256 and one of 232. Zero is an error
at preparation or on a non-empty call. Empty one-shot calls still return
an empty vector or zero without accessing the database.

Changing the width can change observable behavior. Suppose the 201st
of 300 inputs duplicates the first key. With ordinary constraint handling
and autocommit, width 128 leaves 128 rows committed, width 64 leaves 192
and width 256 leaves none. PostgreSQL statement triggers also see
different numbers of statements inside a transaction. Use a caller-owned
transaction for atomicity and [measure sizing on your workload](GROUP_PERFORMANCE.md).

For large PostgreSQL imports in an explicit transaction, [binary COPY](BINARY_COPY.md)
accepts `without_keys | postgres::binary_copy{}` and sends one stream of rows.

## Bulk lookups

Use `find_many` when positions matter. For example, if only note 7 exists,
the result contains two independent copies of it with an empty slot between.

```cpp
std::array<std::int64_t, 3> ids{7, 42, 7};
auto rows = refql::find_many<note>(db, ids, refql::batch_size{});
auto plan = refql::prepare_find_many<note>(db, ids.size(), refql::batch_size{});
if (plan) {
    auto next = plan->execute(ids);
}
```

The one-shot call accepts a sized contiguous range with the same key
conversion rules as `find`. Empty input succeeds without I/O. Both forms
return `result<std::vector<std::optional<T>>>`. A missing key is a successful
lookup. Binding, execution or decoding errors discard the whole result.
The database compares keys, including any column collation. A filter
using `where(id.in(ids))` has different semantics. It selects matching
rows once and does not provide a slot for each input.

A move-only plan takes a positive count and accepts exactly that many
keys as `std::span<const key_type_t<T>>` per execution. It retains the
backend session and never retains the keys. Omit the sizing policy for groups
of up to 128 keys. `batch_size{}` selects 128 on SQLite and 512 on
PostgreSQL. `batch_size{n}` sets a positive maximum. The backend parameter
limit also applies, with one parameter per key. A plan prepares at most
two statements, one for full groups and one for any remainder.

PostgreSQL also accepts an explicit strategy for probing an indexed key.

```cpp
auto options = refql::postgres::lateral_lookup{} | refql::batch_size{512};
auto rows = refql::find_many<note>(db, ids, options);
auto plan = refql::prepare_find_many<note>(db, ids.size(), options);
```

Each group uses one correlated `LEFT JOIN LATERAL`. This can help when
the ordinary join scans the table for each group. A small table or an
ordinary join already using the key index may be faster without it.
The strategy alone keeps the 128-key maximum. Either composition order
works. See the [plan and timing comparison](LATERAL_LOOKUPS.md).

PostgreSQL sends a one-shot lookup, update or erase fitting one group
as a single parameterized command. The same SQL and input checks apply.
Explicit plans retain their named statements. Calls spanning multiple
groups still prepare the full group and any shorter tail up front.

Groups run in sequence without an implicit transaction. When all groups
must share a snapshot, choose a transaction and isolation level that
provide one. See the [lookup measurements](LOOKUP_AND_MUTATION_PERFORMANCE.md).

## Bulk updates and erases

For one change across all rows matching a filter, use a
[typed or dynamic update or erase](MUTATIONS.md). These builders also
support records without a primary key.

```cpp
// parts is a contiguous range of part records. ids contains part keys.
auto updated = refql::update_many(db, parts);
auto erased = refql::erase_many<part>(db, ids, refql::batch_size{256});
```

Both operations return `refql::result<std::int64_t>`. They sum direct
affected counts, including zero for missing keys or skipped changes.
An update writes all persisted non-key fields. A generated key still
identifies the target row. A record consisting solely of a key supports
erase. The input must be a sized contiguous range. One-shot erase accepts
the same non-narrowing key conversions as `erase<T>`.

Keys must be distinct across the entire call and support equality.
Duplicate keys fail before the first write, including duplicates in
different groups. C++ equality must agree with stored key equality.
Pay particular attention to custom codecs and database collations.
Repeated changes to a single key should use separate calls. Increasing
keys need no scratch storage. Unsorted ordered keys use a sorted vector
of pointers, leaving the input unchanged. Keys with equality alone can
require quadratic comparisons.

Use `prepare_update_many<part>(db, n, options)` or
`prepare_erase_many<part>(db, n, options)` for repeated executions.
The move-only plan takes exactly `n` objects or keys of the mapped key
type through `execute`. It retains the session, a prepared full statement
and a tail statement when needed. Each execution checks keys and binds
fresh values. Plans reject zero counts and mismatched input sizes.
An empty one-shot range returns zero without accessing the connection.

| Backend | Statement strategy |
|---|---|
| SQLite | Rebind one prepared UPDATE or DELETE per input, in input order |
| PostgreSQL | UPDATE FROM a typed VALUES list, or DELETE using IN. One-row groups use ordinary CRUD SQL |

Both operations accept `batch_size` alone or in a singleton
policy set. Omission caps groups at 128 inputs. `batch_size{}` requests
the backend preference and `batch_size{n}` supplies a positive maximum.
PostgreSQL automatically targets 512 rows and 4,096 parameters. Each
update binds every persisted field, including the key, and each erase
binds just the key. SQLite always uses one row per statement. Backend
limits apply even with an explicit maximum.

PostgreSQL also accepts `postgres::key_prefilter{}` for updates with
built-in integer keys, including generated keys. Use it alone, in a
singleton policy set or with a batch size in either order.

```cpp
auto options = refql::postgres::key_prefilter{} | refql::batch_size{512};
auto changed = refql::update_many(db, parts, options);
auto plan = refql::prepare_update_many<part>(db, parts.size(), options);
```

For groups of two or more, the extra `IN` predicate reuses the key
parameters from `VALUES`. It can help PostgreSQL use the primary key
index when the ordinary join scans the table. Compare with a smaller
ordinary group on representative data. See [plans and timings](KEY_PREFILTER.md).

The caller controls transactions. A later constraint or encoding failure
may follow successful writes. There is no partial count or retry.
Grouping can change statement triggers and autocommit boundaries.
Within a PostgreSQL statement, row execution order is unspecified.
For ordered side effects, use one-row groups. Use an explicit transaction
or savepoint when all groups need to succeed together.

See [shared tests](../tests/shared/changes.hpp) and [benchmarks](BULK_WRITE_PERFORMANCE.md).

## Existing data and transactions

CRUD targets `main` with explicit columns and quoted identifiers. Transient
fields are skipped. [Validate existing tables](VALIDATION.md) explicitly
before relying on their constraints. CRUD never creates or migrates a table.
The backend binds values via [codecs](CODECS.md) and decodes each row before
advancing the statement. A row decoding failure fails the whole list.

Use the [transaction guard](SQLITE.md) for a batch. CRUD never starts a
transaction or retries. A returned key inside a transaction is provisional
until commit. Rolling back leaves the caller's C++ objects unchanged. A
failure while decoding a returned key can occur after SQLite has written
the row. Use a transaction when the write and successful decoding must
succeed together.

See [backend dispatch](BACKENDS.md) and the [integration tests](../tests/crud/crud.cpp).

## Preparing an operation for reuse

SQLite and PostgreSQL support explicit preparation for a fixed entity and
operation. Preparation contacts the database immediately and can fail.
The returned move-only operation owns its statement and retains the session.
It can outlive the connection wrapper. Destroy it before explicitly closing
the connection. Use one operation at a time on its session.

```cpp
refql::result<void> save_notes(auto& db, std::span<const note> notes)
{
    auto insert = refql::prepare_insert<note>(db);
    if (!insert)
        return refql::unexpected(std::move(insert.error()));
    for (const note& value : notes) {
        auto key = insert->execute(value);
        if (!key)
            return refql::unexpected(std::move(key.error()));
    }
    return {};
}
```

| Factory | Execute on the successful operation | Same result as |
|---|---|---|
| `prepare_insert<T>(db)` | `op.execute(object)` | `insert(db, object)` |
| `prepare_find<T>(db)` | `op.execute(key)` | `find<T>(db, key)` |
| `prepare_list<T>(db)` | `op.execute()` | `list<T>(db)` |
| `prepare_update<T>(db)` | `op.execute(object)` | `update(db, object)` |
| `prepare_erase<T>(db)` | `op.execute(key)` | `erase<T>(db, key)` |

Each call binds fresh values. SQLite resets the statement and clears
bindings even after a failed bind, read or step. PostgreSQL checks binary
parameter types against its named statement. After a server error in a
transaction, roll back the transaction or recover at an existing savepoint
before trying another operation. The application controls transactions,
retries and the lifetime of every prepared operation. Without an explicit
transaction an earlier successful insert can remain committed after a later
failure. Prepare again after changing the schema.
