# PostgreSQL backend

See the [native PostgreSQL guide](POSTGRES_NATIVE.md) for session options,
diagnostics, cancellation, notifications, query plans, native codecs,
qualified names, routines, data transfer and maintenance.

The optional backend targets PostgreSQL **17**, tested with server and libpq
**17.12**. The test image pins that server patch by digest in [dev](../dev).
The development image uses the pinned GCC image's `libpq-dev`. CMake requires libpq 17 or newer for
[`PQclosePrepared`](https://www.postgresql.org/docs/17/libpq-exec.html).
The test suite checks the server major version and prints both versions.
Other majors have no compatibility claim.

## Build and test

From the checkout, run

```sh
./dev postgres test debug
./dev postgres test release
```

These commands build the common code and PostgreSQL backend in `build/docker/postgres-gcc-16.2/`.
The helper creates the separate `refql-postgres-dev:16.2` image on first use.
Rebuild it with `./dev postgres image` after Dockerfile changes.
Each test run creates an ephemeral PostgreSQL server with an isolated
loopback interface. The runner shares its network namespace. The server
uses trust authentication only inside that namespace. Docker publishes no
port and the helper stops the server on exit. Examples and runtime benchmarks
also start a disposable server. Builds, packaging and interactive shells
need no running server.

For CLion, duplicate the existing Docker toolchain and CMake profile, use
`refql-postgres-dev:16.2`, set `-DREFQL_BUILD_POSTGRES=ON -DREFQL_BUILD_SQLITE=OFF`, choose a separate
build directory such as `build/clion/postgres-debug` and reload CMake.
Run the commands above in the project terminal for disposable integration
tests. For a direct CTest or IDE run, set `REFQL_TEST_POSTGRES` in the test
environment to a libpq connection string for an **empty, disposable**
PostgreSQL 17 database reachable from the test process. The test role needs
permission to create temporary tables, schemas and objects in `public`.
The extension test exercises hstore if available and uninstalled. Keep credentials
outside the checkout. Without that variable the PostgreSQL tests report
a skip (exit 77). The library itself never reads this test variable.

For a native PostgreSQL-only build with the reflection toolchain and libpq
development files installed, use

```sh
cmake -S . -B build/pg -G Ninja -DREFQL_BUILD_POSTGRES=ON -DREFQL_BUILD_SQLITE=OFF
cmake --build build/pg
ctest --test-dir build/pg --output-on-failure
```

Both flags are independent. `./dev test` runs the common tests without
either backend. `./dev postgres test` adds PostgreSQL only. Link `refql::postgres` for the C++20
driver or `refql::postgres_mapping` for the C++26 reflected API. The latter
links the driver, schema implementation and common headers. Rebuild both
drivers and their consumers after upgrading. M16d adds a trailing
`std::any details` after `refql::error::sqlstate`. M16i also extends
`postgres::open_options` with a schema name. Both change binary layout.

## Using the same entities and operations

```cpp
#include <refql/postgres.hpp>
#include <refql/crud.hpp>
#include <refql/query.hpp>

struct book
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    std::string title;
};

refql::result<std::vector<book>> example(refql::postgres::connection& db)
{
    if (auto created = refql::create_table<book>(db); !created)
        return refql::unexpected(created.error());
    auto id = refql::insert(db, book{0, "Systems"});
    if (!id)
        return refql::unexpected(id.error());
    auto query = refql::select<book>().where(refql::field<^^book::id> == *id);
    return refql::execute(db, query);
}
```

Open the session explicitly with `refql::postgres::connection::open(conninfo)`.
It accepts [libpq connection options](https://www.postgresql.org/docs/17/libpq-connect.html)
and selects UTF-8 client encoding. The example assumes a new table.
Use `validate_table<T>` or `validate_schema<Ts...>` on existing databases.
The [two-backend test](../tests/postgres/both.cpp) executes the same query
object with both connection types in one process.

## Ownership and errors

- All I/O is blocking. Serialize access to a session and its dependents.
  Connections, prepared statements, transaction guards, result buffers,
  parameter lists and cursors have move-only ownership. Statements, guards
  and cursors retain the session after the connection wrapper moves or dies.
  Explicit connection close fails while those dependents remain.
- `db.execute(sql, params)` sends one statement with binary parameters
  and returns an owning `result_buffer`. Rows and columns start at zero.
  `row(i)` returns a borrowed view that detects expiration. Byte and name
  views borrow from the underlying result. Buffered results can outlive
  the session. `affected_rows()` requires a command with a row count.
- For buffered results of at least 16 rows, the driver checks the column
  formats once and stores one type OID per column if all are binary.
  The array moves with the result. Smaller results, streams and results
  containing text-format columns use direct libpq metadata checks.
  Each read still checks the requested type, including for NULL.
- Use `parameter_list` and `bind_value(params, 1, value)` in consecutive
  one-based order. Slots own their bytes. The protocol limit is 65,535.
  `bind_record` needs an empty list and clears partial writes on failure.
  `read_record<T>` matches the entire row by persisted names.
- `db.prepare(sql)` creates a named server statement with server-inferred
  parameter types. Cast ambiguous parameters, for example `SELECT $1::bigint`.
  Repeated `stmt.execute(params)` requires the exact count and types. Explicit
  `stmt.close()` reports errors. The destructor releases it best effort.
  The driver sends preparation and description together, then waits for
  both replies. There is no statement cache.
- One-shot record INSERT, UPSERT, INSERT SELECT and UPDATE or DELETE
  with RETURNING use [two exchanges](DECISIONS.md#d111--postgresql-one-shot-writes).
  The first obtains the server's type list. After checking every parameter
  including typed NULLs, the driver sends execution and statement close
  together. Binding errors issue no write. A server error inside an
  explicit transaction still requires rollback or savepoint recovery.
  Repeated commands can use a prepared plan to avoid setup on each call.
  Ordinary SELECT, direct single-row CRUD and count-only filtered UPDATE
  and DELETE keep their existing parameterized paths.
- `begin_transaction()` starts one explicit transaction. Commit and rollback
  return checked results. A failed transaction rejects commit until rollback.
  Guard destruction rolls back unfinished work. Avoid mixing a live guard
  with raw transaction control. PostgreSQL errors can abort the transaction.
  Use explicit savepoints when the application needs recovery within it.
- A server failure carries the five-character SQLSTATE when available,
  libpq result status in the numeric fields, message and operation. Local
  errors use `-1` and an empty SQLSTATE. Error text may include server context
  or data. Treat it as sensitive.
- Native handles are borrowed. Link `PostgreSQL::PostgreSQL` and include
  `<libpq-fe.h>` for direct use. Leave the session idle, blocking and in
  UTF-8 mode. Use the [binary COPY policy](BINARY_COPY.md) for imports.
  Starting raw COPY through `execute` closes the connection to avoid reusing a partial protocol exchange.

## Physical types

| C++ type | PostgreSQL representation |
|---|---|
| Signed 8/16, unsigned 8 bits | `smallint` |
| Signed 32, unsigned 16 bits | `integer` |
| Signed 64, unsigned 32/64 bits | `bigint`, through INT64_MAX |
| `refql::decimal<S>`, `refql::money<Tag, S>` | `bigint` coefficient in the [declared scale](DECIMALS.md#storage-and-schema) |
| `bool` | `boolean` |
| `float`, `double` | `real`, `double precision`, finite only |
| `std::string` | `text`, no embedded NUL |
| `std::vector<std::byte>` | `bytea`, including empty data |
| `std::chrono::sys_seconds` | `timestamptz`, whole seconds only |
| `std::chrono::sys_time<milliseconds>`, `sys_time<microseconds>` | `timestamptz`, checked precision |
| `std::chrono::sys_days`, `refql::time_of_day` | `date`, `time` |
| Standard fixed durations from days through microseconds | `bigint` ticks in the [declared unit](TEMPORAL.md#storage) |
| `std::optional<T>` | Same type, nullable |

The [codecs](../include/refql/postgres/codec.hpp) check binary type OIDs,
lengths, integer ranges and precision. Even NULL must have the expected
type. Cast raw SQL results explicitly when necessary. Timestamp encoding
uses microseconds relative to 2000-01-01 UTC. The whole-second codec rejects fractional
seconds and infinities. See [native values](POSTGRES_NATIVE.md#native-values)
for microsecond timestamps, exact decimals, UUIDs, JSON and arrays. A [custom codec](../tests/postgres/custom.cpp)
can reuse a supported physical type. Use a matching encode/decode contract
and validate application-specific values there.
For relationship predicates, [the royalty rate example](RELATIONSHIP_PREDICATES.md#custom-domain-operands)
shows how to share the domain conversion while leaving binary encoding
to the PostgreSQL driver.

## Schema and CRUD

Generated operations qualify tables in the connection schema (default
`public`) and quote identifiers.
Identifiers are case-sensitive and limited to 63 bytes. A dot in an
annotation is part of the name. Pass a schema separately to
`connection::open(conninfo, schema)` or set `open_options::schema`.
`postgres::schema_sql<T>(db)` previews that connection's table and index
statements. The no-argument overload uses `public`.
Create referenced tables first. Creation executes each statement separately.
Wrap calls in an explicit transaction for atomic schema changes.

Generated keys use [BY DEFAULT identity](https://www.postgresql.org/docs/17/ddl-identity-columns.html)
on a `bigint` primary key. Inserts omit generated fields. The key-returning
operations use `RETURNING` even for supplied keys. [Count-only bulk inserts](CRUD.md#when-only-the-count-matters)
read the command's affected count instead. Sequence values can have
gaps. Explicitly inserting an identity value in raw SQL can leave its
sequence behind. Update and erase return affected row counts.

[Bulk lookups](CRUD.md#bulk-lookups) use an ordinary left join by default.
For indexed keys, [`postgres::lateral_lookup{}`](LATERAL_LOOKUPS.md) requests
a correlated lookup per key within each statement.

[Bulk updates and erases](CRUD.md#bulk-updates-and-erases) group distinct keys
into bounded statements. [`postgres::key_prefilter{}`](KEY_PREFILTER.md)
can help integer-key updates use the primary key index.

[Binary COPY](BINARY_COPY.md) imports supplied or
generated-key entities in one count-only command per call. It locks and
checks the target in the caller's transaction before transmission.

For repeated generated-key inserts in an explicit transaction,
[`refql::postgres::pipelined{}`](PIPELINED_INSERTS.md) allows up to 64
outstanding commands by default. Pass `refql::postgres::pipelined{32}` to
limit each window to 32. The driver temporarily reserves the session
and uses libpq 17's `PQsocketPoll` for socket waits. The public call is
synchronous. See the [measurements](PIPELINE_PERFORMANCE.md).

The [inspector](../src/postgres/validation.cpp) reads the PostgreSQL catalogs
using bound table names. It compares ordinary tables, persisted columns,
exact physical types, nullability, identity mode, primary and unique keys,
ordinary btree indexes including [composite indexes](SCHEMA.md#composite-indexes) and [composite or scalar foreign keys](COMPOSITE_KEYS.md) with update/delete
actions. It compares [defaults and generated expressions](DEFAULTS.md)
using the schema parser. [CHECKs and named indexes](CONSTRAINTS.md)
use the same parser for predicates and expression keys. Deferrable or
unvalidated foreign keys remain unsupported.
Compatible mode tolerates extra nullable or defaulted columns and extra supported
nonunique indexes. Composite indexes must match the declared column order,
directions and NULL placement on nullable columns. Custom operator classes and
included columns are unsupported. Binary decoding still requires the declared physical type.
For consistent multi-statement inspection during concurrent DDL use an
application-controlled transaction with a suitable isolation level.

Validation covers the mapped subset. It does not certify permissions,
CHECK expressions, triggers, row-level policies, inheritance, sequence
settings or stored data. SQLite's foreign-key scan and transaction modes
remain specific to SQLite. The application owns migrations.

## Queries and streams

Typed and dynamic queries, runtime selection, projections, inner and left
joins, grouping, HAVING, ordering and paging use the common API. PostgreSQL
binds `$1`, `$2` and subsequent operands in WHERE, HAVING, limit, offset order.
Ascending order puts NULL first and descending order puts NULL last.
For any required column on the root or an inner-joined source, refql emits
just the direction so PostgreSQL can use normal index order. This assumes
the mapped nullability matches the database. Validate pre-existing tables explicitly.
Fields introduced by a left join, optional columns and aggregates retain
explicit NULL placement. Text order depends on collation.

For a limited page ordered by two required integer fields with the key
last, PostgreSQL can use an extra index bound for an explicit filter of
the form `team > x OR (team = y AND id > z)`. The renderer retains the
filter and reuses the same three parameters, even when `x` and `y` differ.
The descending form requires both comparisons and both sort directions
to reverse. This guard only applies to that explicit filter shape.
For a known last record, [keyset pagination](KEYSET.md) already emits a
single comparison for required fields in one direction. See the
[P6 measurements](ORDERED_PAGES.md#p6--postgresql-index-bounds).

For [mixed or nullable keyset pages](KEYSET.md#mixed-orders-and-nullable-fields)
with a matching index, the renderer can combine disjoint ranges using
`UNION ALL`. Each branch uses the same limit as the final page. The
first page and manually composed filters keep their existing SQL.

Integral sums return checked `bigint`, floating
sums and averages return double precision. Counts measure presence.
Other [aggregates](../src/postgres/aggregate.cpp) check input domains so an
invalid input cannot disappear behind a minimum or maximum. These checks
use a guarded conversion that reports SQLSTATE `22P02` for invalid input.
PostgreSQL arithmetic and rounding can differ from SQLite.

`execute` buffers the result. `stream` sends the query immediately and
uses [libpq single-row mode](https://www.postgresql.org/docs/17/libpq-single-row-mode.html)
by default. [`postgres::chunked{n}`](STREAMING.md#postgresql-chunked-streaming)
requests up to `n` rows per result for `stream` or `for_each_view`.
The optional [`postgres::active_wait`](STREAMING.md#active-waiting-between-chunks)
policy lets the client check for input briefly before blocking between chunks.
The connection is busy until exhaustion or close. Each `next()` decodes
an owning row. A server error may arrive after earlier rows or during
explicit close. Early close and destruction **drain the remaining results**
and can block. Use a limit when only a few rows are needed. Pending guard
rollback and statement disposal run after the drain. Destructors suppress
cleanup errors. Call `close()` explicitly when the outcome matters.
