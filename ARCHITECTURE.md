# refql — Architecture

This document describes the design baseline. The [SQLite driver contracts](docs/SQLITE.md) describe the implemented M1 layer. See `docs/DECISIONS.md` for the status of each significant decision. The project and namespace are `refql`; other public API names and code examples remain provisional.

## 1. System boundary

refql is a standalone library that bridges C++ data models and relational databases. Applications define their own entity types and business rules.

```mermaid
flowchart TD
    App[Application] --> API[Public database API]
    API --> Query[Query and CRUD orchestration]
    API --> Driver[Driver / resource wrappers]
    Query --> Meta[Reflected relational metadata]
    Query --> Mapping[Record mapping and codecs]
    Query --> Requests[Operation requests and callbacks]
    Mapping --> Meta
    Mapping --> Driver
    Requests --> Meta
    Requests --> Backend[ADL-selected backend overloads]
    Backend --> Driver
    Driver --> SQLite[SQLite native API]
    Driver --> PostgreSQL[PostgreSQL libpq]
```

Arrows indicate intended use/dependency direction, not runtime call order. The concrete boundaries should be validated as small implementation slices emerge.

## 2. Component responsibilities

| Component | Responsibility | Must not own |
|---|---|---|
| Core / public API | Database operations, error model, ownership contracts, high-level composition | Application-specific behavior |
| Reflection utilities | Enumerate supported members, inspect types and annotations, expose compile-time information | SQL syntax, native DB resources |
| Relational metadata | Entity/table/column identities, constraints, logical SQL value descriptions | Connection state, statement execution |
| Mapping and codecs | Convert values, bind objects, decode rows and projections | Schema mutation policy, hidden I/O |
| Query / schema | Structured statements, CRUD, schema generation, query expression representation | Native handles, implicit persistence |
| Backend operations | Interpret requests, choose storage representation and execute using native resources | Application entity types |
| Backend driver | Connect, prepare, bind, step, read, finalize, errors, transactions | Reflected entities or application models |

The reflection and metadata layers stay independent of `sqlite3.h` and `libpq-fe.h`. Both C++20 drivers compile independently of entity declarations and reflection. Each backend generates its own SQL. The common request contract works with non-SQL storage as well. See the [backend diagram](docs/BACKENDS.md).

[The result type](include/refql/expected.hpp) uses one tagged union
implementation across driver, callback and reflection boundaries.
`refql::result<T>` fixes the error type to `refql::error`. Its underlying
type is independent of the language mode of the caller or library.
For non-void results the union holds either the value or a unique
owner of a [diagnostic](docs/ERRORS.md#diagnostic-storage). The void
specialization keeps its inline diagnostic.

## 3. Public abstraction levels

### Explicit SQL / native wrapper

The lowest layer should be usable without reflection. It owns or borrows connections, statements, transactions, and result views with clear lifetimes. It can execute arbitrary SQL, bind values, iterate rows, and surface useful database error information.

### Reflected object mapping

For ordinary persisted records, generate mapping descriptors from supported fields and annotations. Bind records to prepared statements and reconstruct records from results. Allow hand-written SQL with typed result decoding as well as automatically generated CRUD.

### Typed and dynamic query generation

[M6a](docs/QUERY.md) provides typed comparisons, Boolean predicates,
sorting, limits and offsets. A query owns runtime operands. Supply a
connection when calling `refql::execute` or `refql::stream`.

```cpp
int minimum_age = get_minimum_age();
auto q = refql::select<User>()
    .where(refql::field<^^User::age> >= minimum_age)
    .order_by(refql::field<^^User::created_at>.descending())
    .limit(10);
auto users = refql::execute(db, q);
```

Field and operand constraints are compile-time checks. Live schema
validation remains an explicit operation. See section 7.1 for [dynamic queries](docs/DYNAMIC.md).

## 4. Reflection and entity metadata

M3 implements the [record descriptor and visitor](include/refql/reflection/record.hpp)
in the SQLite-independent `refql::reflection` target. A static member sequence
supports compile-time expansion and a separate array exposes names at runtime.
The shape check inspects all non-static data members and rejects records with
inaccessible fields to avoid accidental partial mappings. Inheritance and
bit-fields are excluded. The [M3 contract](docs/MAPPING.md) covers the supported
record subset. M4 builds the persisted subset from those fields.

M4 adds an SQLite-independent [entity descriptor](include/refql/reflection/entity.hpp).
It reads annotation values during constant evaluation and retains a static
sequence of persisted members. Table and column names default to C++ identifiers.
`table` and `column` provide stable SQL names. `transient` excludes a field
before codec selection, binding, decoding and DDL generation. `std::optional`
determines nullability. `primary_key`, `not_null`, `unique` and `indexed`
declare single-column constraints and indexes. Repeatable type-level
`composite_index` annotations resolve ordered persisted names to static
spans of column positions. Both schema validators group catalog rows by
physical index and match complete lists before checking single columns.

The [SQLite schema layer](include/refql/sqlite/schema.hpp) derives physical
type names from the codecs at compile time. It formats quoted identifiers and
SQL at runtime. The [M4 contract](docs/SCHEMA.md) covers validation, explicit
creation and caller-owned transactions. M5 retains assigned keys by default.
An explicit generated `std::int64_t` key uses the SQLite rowid. Applications
own migrations.

[M29](docs/DEFAULTS.md) separates the write policy in `column_metadata`
from the sparse expression list on `sql::ast::create_table`. Each backend
resolves the schema AST against its codec types. INSERT commands pass
ordered destination positions through the existing ADL operation. Both
drivers omit identity and computed fields before allocating parameter
slots. Explicit validation compares the catalog AST with the declared
definition. This adds no catalog access to a write.

[M30](docs/CONSTRAINTS.md) discovers optional `schema_of` declarations
by ADL. The table description borrows static spans of CHECKs and named
indexes. Each key or predicate refers to an immutable expression tree.
A `schema_expr` query leaf carries that tree and the positions of its
field references. The renderer qualifies those fields at the query source
and keeps runtime parameters in the ordinary binding traversal. Catalog
syntax is input to explicit inspection and comparison only.

[M31](docs/TEMPORAL.md) uses scalar operation and domain IDs for UTC
instants, dates, times of day and fixed-duration units. A common C++20
result table checks temporal arithmetic during typed construction, runtime
field selection and driver validation. This preserves the existing node
layout and ADL dispatch. Schema expressions have a smaller deterministic
subset that uses native SQL in both DDL and indexed lookups.

[M32](docs/DECIMALS.md) maps exact fixed-point values to signed coefficients.
The scalar domain encodes scale 0 through 18. Currency compatibility is
checked where both C++ domains are available, including runtime field
resolution. The renderer only needs scales and rounding. Scalar and
aggregate equality include rounding, so changing a rounding policy changes
the prepared shape. Both drivers retain the existing ADL operation boundary.
SQLite and host arithmetic share the C++20 kernel. PostgreSQL uses native
integer and numeric operations. See [D120](docs/DECISIONS.md#d120--fixed-point-decimals-and-currency-tags).

[M33](docs/JSON.md) records the document representation in column
metadata. Scalar programs contain one child per path segment, preserving
the difference between a text key and an integer index. Reflection freezes
schema paths as literal leaves, while ordinary queries bind each segment.
SQLite converts JSONB at the SQL boundary and PostgreSQL uses its native
wire format. Both decoders expose UTF-8 through the existing ADL hooks.
See [D122](docs/DECISIONS.md#d122--json-storage-and-typed-paths).

M18 resolves [composite constraints](docs/COMPOSITE_KEYS.md) into ordered
groups. Each primary component is immutable through updates. The group
establishes uniqueness. The C++26 layer owns typed key values and maps
them to bound slots and RETURNING columns. C++20 backends receive spans
of persisted positions and ordinary callbacks through the same ADL hooks.
The legacy `key_index` identifies the first component or the keyless sentinel.
Use `table_metadata::key()` for the whole identity.

M4.1 resolves a foreign key's target member and checks its type and annotations
at compile time. The runtime descriptor exposes the persisted table and column
names and the two referential actions. Self-references work because resolving a
target reads its annotations directly without building another entity descriptor.
SQLite connections enable enforcement on open. M8a.1 adds
[`relationship<Member>`](include/refql/reflection/relationship.hpp), which
exposes both reflected endpoints and their persisted indexes. The original
foreign-key annotation supplies the target. The schema descriptor supplies
its validated names and actions. M8a.2 uses these endpoints for explicit joins.

## 5. Codecs and representation

Keep type conversion distinct from member discovery. M2 implements [SQLite value codecs](docs/CODECS.md) through
`refql::sqlite::codec<T>`. The `codable<T>` concept checks the declared storage class,
binding and reading operations. Each non-NULL value maps to a single SQLite storage
class. The optional specialization adds NULL handling. The table summarizes the
initial mapping, with the linked contracts governing conversion and ownership.

| C++ type | Initial SQLite representation | Notes |
|---|---|---|
| Signed and unsigned integers, within range | INTEGER | SQLite integer range is signed 64-bit |
| `bool` | INTEGER | Require 0 or 1 |
| `float`, `double` | REAL | Finite values, exact conversion only |
| `std::string` | TEXT | Sized UTF-8, including embedded NUL |
| Byte buffers | BLOB | Distinguish empty BLOB from NULL |
| `std::optional<T>` | T or NULL | SQL NULL is not a default value |
| `std::chrono::sys_seconds` | INTEGER | Whole Unix seconds |
| Other [temporal values](docs/TEMPORAL.md#storage) | INTEGER | Signed ticks in a known unit or microseconds since midnight |
| Enums / strong types | Explicit codec | Do not assume representation is stable |

SQLite storage classes and column affinities are not the same as a statically enforced C++ type system. Use checked conversions, test mismatches and overflow, and consider STRICT tables where useful without making them a hidden assumption.

The drivers expose typed binding and row reading. [Shared mapping](include/refql/detail/mapping.hpp) visits members in declaration order and resolves output names. SQLite writes to a statement and PostgreSQL writes to an owning parameter list. Each supplies its own codecs and row view.

The mapper binds one anonymous parameter per persisted field in declaration order. It reads
hand-written SQL by exact column name, checking the complete projection before
default construction and field assignment. Missing and duplicate names are
errors even when a field is optional. The mapper delegates each value to its
codec. See [D019](docs/DECISIONS.md#d019--reflected-record-mapping-2026-12-14).

## 6. RAII, errors, and lifetimes

M1 implements [D017](docs/DECISIONS.md#d017--native-sqlite-resource-ownership-and-results-2026-12-14)
in the compiled C++20 target `refql::sqlite`. The [SQLite API](docs/SQLITE.md)
specifies the detailed ownership, threading, error and invalidation contracts.

- [C++20 connection factories](docs/CONNECTION_FACTORIES.md) own immutable
  opening arguments. Each call opens an independent session. Local reuse
  checks dispatch to the backend through ADL without issuing SQL.
- [Synchronous pools](docs/CONNECTION_POOLS.md) reserve capacity before
  opening a connection. A move-only lease owns a stable connection and
  supplies its ordinary reference to mapped and native operations.
  [D096](docs/DECISIONS.md#d096--pool-checkout-and-retirement) keeps
  capacity attached to dependent resources. Optional ADL reset and validation
  run on checkout. SQLite pools bind to their creating thread.
  [Scoped helpers](docs/CONNECTION_POOLS.md#scoped-work) reuse driver
  transaction guards. Shutdown rejects new leases while current borrowers
  retain their connections.
- [M20 asynchronous execution](docs/ASYNC.md) uses a separate C++20 pool
  and a bounded queue. Workers open connections with M19 factories and
  invoke synchronous operations locally. Futures and awaitable operations
  transfer owning results. Jobs can observe a cooperative stop token.
  A separate C++26 header snapshots mapped inputs and calls the existing
  CRUD and query functions. Each transaction job stays on one worker.
  Prepared handles route successive jobs to that worker. Async streams
  bound the queue of owning rows and close their cursor on the producer.
  An optional executor can dispatch completion to the application.
  Eager tasks publish results independently of frame destruction. The
  returned handle and final awaiter coordinate cleanup through one atomic
  flag in the promise. See [D114](docs/DECISIONS.md#d114--eager-task-frame-lifetime).
- Connections and statements are move-only. Statements and transaction guards
  retain internal connection state. Explicit close fails while dependents remain.
- Transaction guards are move-constructible. Commit is explicit and destruction
  attempts rollback for active transactions. Connections are thread-confined.
- Each statement owns its SQLite VM. A row view checks its statement's lifetime
  and generation. Extracted text and byte views borrow the current row.
- `refql::result<T>` carries either a value or an owning error. Stepping returns
  an optional row on success. Explicit cleanup reports errors. Destructors never throw.
- M3 returns owning records. M5 uses `result<std::optional<T>>` to distinguish a
  successful lookup with no matching row from failure. Error categories beyond
  the native driver and throwing convenience APIs remain open.

## 7. SQL generation and safety

The SQLite backend generates SQL from structured metadata and query descriptions. Quote identifiers with backend rules and bind runtime values through placeholders. Never construct SQL by concatenating untrusted values. Raw SQL is intentionally a first-class capability, but a raw fragment is distinct from a safe structured expression.

Compile-time generation is desirable for static schemas, statements and query structures where it is useful and compiler-supported. Runtime query construction is valid for dynamic filters and variable-length inputs. Do not force compile-time SQL at the cost of brittle code.

Define SQL-specific semantics explicitly. For example, SQL NULL comparisons require `IS NULL` / `IS NOT NULL`; ordinary equality with a bound NULL does not behave like C++ optional equality. AND/OR precedence, empty `IN` lists, ordering of NULLs, and unsupported backend operators must not silently change meaning.

[M5 CRUD](docs/CRUD.md) uses single-table operations, explicit column lists
and one primary key. Insert returns a typed key, find returns an optional
record, and list returns owning records. Update and erase report the direct
row count. SQLite binds the key last on update and by default steps INSERT RETURNING
through completion. Transaction boundaries remain explicit.

[Bulk inserts](docs/CRUD.md#bulk-inserts) use the same reflected member
writer with a starting parameter index. The common layer splits the input
into bounded groups. It either matches returned keys to input order or
accumulates affected counts for [count-only inserts](docs/CRUD.md#when-only-the-count-matters).
The `without_keys` policy selects the count result at compile time.
[Group sizing](docs/CRUD.md#choosing-a-group-size) is resolved at runtime,
once per call or preparation. ADL supplies the backend parameter limit,
optional automatic preference, statement preparation and execution.
Keeping automatic sizing opt-in preserves autocommit failure boundaries
and statement trigger frequency for existing calls.
For [SQLite rowid keys](docs/ROWID_KEYS.md) and [PostgreSQL pipelining](docs/PIPELINED_INSERTS.md),
ADL on the connection and policy selects preparation. ADL on the
resulting handle selects execution. The common indexed writer and typed reader keep
entity types out of the compiled driver. A [policy set](docs/POLICIES.md)
owns one value per category. Backend overloads constrain the entire set
and extract the execution settings during preparation. Both ADL calls
remain in the common templates. SQLite checks the rowid alias inside each
execution's transaction and delivers a single integer through the key reader.
PostgreSQL owns the protocol
and requires an active caller transaction for non-empty batches.

[Bulk updates and erases](docs/CRUD.md#bulk-updates-and-erases) validate
key uniqueness before the first write. The backend sets the statement
capacity and prepares each shape. The common layer binds the full group
through the existing update or erase callback, then sums affected counts.
SQLite reuses one statement per key. PostgreSQL groups multiple keys.
For [prefiltered updates](docs/KEY_PREFILTER.md), common templates pass
the complete policy and key type through ADL. PostgreSQL constrains the
key type and reuses the existing key slots in the target predicate.

[Bulk lookups](docs/CRUD.md#bulk-lookups) use the same group planner.
The backend returns one match or miss per input in order. Both SQL
implementations join the input positions to the table so database key
equality decides matches. The common layer materializes owning optionals.

An optional [lookup strategy](docs/BACKENDS.md#bulk-inserts-and-raw-decoding)
selects the backend handle through ADL. PostgreSQL supports
[correlated lookups](docs/LATERAL_LOOKUPS.md) without changing group sizing,
result decoding or transaction boundaries.

For a one-shot lookup, update or erase fitting a single group, PostgreSQL
provides a [direct execution handle](docs/BACKENDS.md#bulk-inserts-and-raw-decoding)
through ADL. The same writers and readers run over one parameterized command.
Explicit plans and multi-group operations still prepare statements.

[Filtered updates and erases](docs/MUTATIONS.md) share the SELECT predicate
builders and binding visitor. The common layer passes assignment indices
and predicate nodes through ADL. Each backend chooses statement execution
and affected counts. Preparing a mutation fixes the ordered targets and
predicate shape while allowing values to change.

[PostgreSQL binary COPY](docs/BINARY_COPY.md) uses a separate count-only
operation. The common templates dispatch on the complete policy set and
then on the returned plan. An indexed callback supplies one encoded row
at a time. The driver owns table locking, physical type checks, framing,
session exclusion and protocol recovery.

The [raw record decoder](include/refql/record_decoder.hpp) tracks one
source through a weak owner and execution number. It reuses checked column
positions while that source remains current. Managed queries already scope
their internal decoder to one execution.


### 7.1 Static metadata, runtime values and dynamic query structure

**Design invariant:** use compile-time information wherever it is available without restricting functionality that inherently requires runtime decisions. M6a and M6b share one backend request and execution path.

| Information | Availability / responsibility |
|---|---|
| Entity member identities, types, annotations and SQL names | Compile-time reflection and metadata |
| Operator and field compatibility for statically known operands | Compile-time constraints |
| SQL shape for a fully static expression | Compile-time where useful; runtime lowering also valid |
| Filter values, limits and offsets | Runtime bound parameters where the backend permits |
| Optional predicates, runtime-length lists, grouping and sort field choices | Runtime query composition |
| Database contents, preparation and execution | Runtime |

**Static query path (M6a).** The compiler resolves each reflected member to
its persisted column index and checks its owner. The expression tree holds
typed runtime operands. Each fixed query type supplies a static predicate tree,
sort terms and paging flags. The description contains no backend syntax or
application types. Changing a value preserves the shape. Adding a predicate
changes the type. Repeated `where` calls combine with AND.

For eager execution, ADL selects the backend's compiled `execute_select` overload.
Both drivers traverse [linked expression trees](docs/AST.md#generated-statements)
without a traversal stack. SQLite prepares the statement and invokes the writer.
The writer visits comparison operands left to right, then limit and offset.
Full rows are decoded through the M3 mapper. The [range test](tests/query/range.cpp)
consumes the same request contract in C++20 without SQLite.

**Numeric projections (M25a–M25f).** [Nested expressions](docs/RELATIONAL_QUERIES.md#nested-arithmetic)
use linked scalar nodes alongside the predicate tree. The compiler
builds static descriptions of typed trees with `std::define_static_array`.
Runtime expressions carry checked source positions and owned parameters.
A projection lends its descriptions to the usual ADL dispatch. Both
drivers validate each program before rendering. Parameters appear in
left-to-right leaf order within each projection, ahead of the filters.
[D104](docs/DECISIONS.md#d104--composable-numeric-projections) records
the range checks and PostgreSQL query size constraint.
SQLite selects a domain-specific check during rendering and can reuse
the checks on the alternatives of CASE, COALESCE and NULLIF.
See [D109](docs/DECISIONS.md#d109--sqlite-checked-arithmetic).

**Scalar expressions (M25g–M25l).** Both SELECT builders use the same
typed functions after checking the field domain. A value program can
include ordinary predicates as leaves, so CASE can reuse the existing
comparison, IN and relationship logic. Computed filters and ordering
store their programs and operands alongside correlated predicates and
counts. Prepared statements snapshot the programs and nested predicates.
The C++20 drivers receive non-owning descriptions through existing ADL
calls. The result type selects the same decoder for a computed column
as for a stored field, including caller-owned PMR allocation.
See [D105](docs/DECISIONS.md#d105--scalar-expressions-in-select-queries).

**Computed grouping, aggregates and windows (M25m–M25o).** A grouped
builder owns computed keys and their bindings. Matching subexpressions
become references to those keys. Each aggregate program separates
row-level inputs and filters from group-level comparisons. A window
owns its partition and order expressions, with frame offsets bound last.
The drivers consume these descriptions through the existing SELECT
operations. See [D106](docs/DECISIONS.md#d106--computed-keys-and-aggregate-inputs).

**Writes and correlations (M25p–M25r).** The C++20 descriptions carry
ordered expression programs for computed assignments, returned columns
and subquery operands. A relationship count inside a program records
the parent source separately from the child scope. The existing ADL
operations consume these descriptions synchronously. Prepared handles
copy the structure before dispatch returns and check it before rebinding.
See [D107](docs/DECISIONS.md#d107--expressions-in-writes-and-correlations).

**Conditional upserts (M26).** A conflict action adds a second row
to the assignment and filter scope. Unqualified fields always read the
stored row. Only `excluded` and its runtime counterparts select the
incoming row. The insert description borrows a mutation description
during ADL dispatch. Both drivers share the UPDATE renderer and
parameter ordering. RETURNING returns to the ordinary one-row scope.
See [D110](docs/DECISIONS.md#d110--conditional-upserts).

**Schema expression trees (M27).** The C++20
[SQLite](include/refql/sqlite/parser.hpp) and
[PostgreSQL](include/refql/postgres/parser.hpp) entry points parse a single
SQL expression without a connection. Each supplies its syntax rules to
a shared Pratt parser. A flat postorder tree owns its source, including
literal and identifier spellings. Runtime trees and fixed-size constant
trees expose the same borrowed view and traversal functions. The parser
is independent of the M25 query programs and their runtime operands.
Parsing alone does not establish that an expression is safe to place in
a schema. Backend resolution binds names to a table definition, checks
the supported operations and collects dependencies. Only resolved,
complete trees can be rendered by the matching driver. The C++26
reflection bridge emits nodes from typed expressions without parsing
intermediate SQL. Catalog inspection dispatches through ADL and preserves
individual parse failures. See the [guide](docs/AST.md),
[D112](docs/DECISIONS.md#d112--constant-evaluation-of-sql-expressions)
and [D113](docs/DECISIONS.md#d113--comparing-schema-expressions).

**One-shot writes (P8).** A backend may consume an ephemeral prepared
write handle through the optional `consume_write_handle` ADL hook.
PostgreSQL uses this ownership transfer to queue statement close with
execution after checking the server's parameter types. Reusable plans
keep their original handles. SQLite and other backends without this
hook retain the existing dispatch. See [D111](docs/DECISIONS.md#d111--postgresql-one-shot-writes).

**Execution of computed queries (M25s–M25v).** Projection types select
the existing decoders for owning, borrowed and PMR results. Async
preparation snapshots the command and runs the same preparation on
the selected worker. Both paths use the existing connection and handle
ADL overloads. See [D108](docs/DECISIONS.md#d108--running-computed-queries)
and the [execution guide](docs/RELATIONAL_QUERIES.md#running-computed-queries).

**Dynamic query path (M6b).** `dynamic_select<T>()` creates a stable,
mutable builder. `.dynamic()` on a typed query transfers its clauses and
values into the same representation. A dynamic predicate owns a vector of
contiguous postorder nodes and a vector of operands. Reflection generates one variant
alternative per persisted column, with optionals unwrapped. Construction
uses the column index so repeated types remain distinct. Values use the
same codecs as typed queries.

Each appended predicate has its parameter indexes adjusted by the number
of prior operands. Repeated filters combine with AND. Explicit Boolean
operations preserve grouping. Each `in` list consumes one slot per element.
An empty list evaluates to false, including for NULL columns. SQLite checks
its parameter limit including paging before preparing a statement.

**Runtime field selection.** `dynamic_field<T>::resolve` looks up an exact
persisted name in the reflected descriptor. It rejects missing and ambiguous
names and keeps only the index. A C++26 expansion statement generates
a branch per persisted member. The selected branch uses the M6a expression
if its constraints hold and returns an error otherwise. Known fields retain
compile-time diagnostics. Ordering terms carry the owner type and a fixed
direction. SQLite quotes the canonical name. See the
[dynamic query contract](docs/DYNAMIC.md).

**Keyset pagination (C6).** A [page](include/refql/query/keyset.hpp)
owns a single-source SELECT with a fixed, unique order. Its `after(last)`
operation adds a strict lexicographic predicate. Each term either moves
past the corresponding value or matches it and defers to the next term.
The primary key ends the comparison. Null tests follow the backends'
shared ordering rules. C6.1 represents a multi-column boundary with
one `after_order` predicate when all fields are required and ordered
in the same direction. Both builders use ordinary SELECT descriptions
and binding, including for projections and prepared queries. See the
[page contract](docs/KEYSET.md).

**Typed projections (M7a).** Both builders inherit the same `project`
operations. An explicit object parameter captures the complete builder by
value inside `projected_query<Query, Projection>`. The source entity drives
table metadata, filtering and ordering. The projection determines the
output row type and a static sequence of persisted field indexes. The ADL
request borrows this sequence. SQLite renders only the selected columns.

The [projection decoder](include/refql/query/projection.hpp) reads scalar
and tuple fields by position in the generated list, using checked codecs.
A named output record matches source columns at compile time by exact
persisted name and type. At runtime the complete output record goes through
the M3 mapper. No partial source entity is constructed. See the
[projection contract](docs/PROJECTIONS.md).

**Runtime-selected projections (M7b).** A checked `project` overload
accepts one or more validated selectors or an input range from the same
entity. A projected query owns its ordered indexes. Empty and duplicate
selections fail before execution. Both builders share the M7a SELECT request.

The decoder uses the persisted index to pick a function from a compile-time
table. That function reads the next output position with the corresponding
member codec. Each [dynamic row](include/refql/query/dynamic_row.hpp) owns
a vector of variants in projection order. Each variant keeps its source
index and original member type, so nullable values and repeated types
retain their meaning. See the [runtime projection contract](docs/DYNAMIC_PROJECTIONS.md).

**Projection lookup and batches (C1).** A reusable position checks
field identity before indexing an owning row. The optional
[`execute_batch` collector](include/refql/query/dynamic_batch.hpp)
uses the same synchronous ADL request and checked projection decoder.
Its read-only views borrow contiguous rows and a common inverse lookup
table. An exact reservation hint permits a single value buffer. Stepping
backends fill blocks without a count query.

**Lazy result sets (M7c).** `stream` shares validation, binding and
decoding with `execute`. It dispatches `open_select` synchronously, then
retains a native cursor and a copy of the projection decoder. Runtime
projections own their indexes. No request spans or callback references
escape. SQLite uses its existing move-only statement as the cursor.

The [result set](include/refql/result_set.hpp) calls `next_row` and
`close_cursor` through ADL. A single-pass input range exposes one checked
element at a time. Explicit `next()` returns an optional owning row inside
a result. Both paths release the cursor on exhaustion or failure. Early
exit supports continuation, explicit cleanup or RAII destruction.
See the [streaming contract](docs/STREAMING.md).

[PostgreSQL chunked streaming](docs/STREAMING.md#postgresql-chunked-streaming)
uses a policy-aware `open_select` overload selected by the common layer.
The cursor advances inside one libpq result before fetching another.
A checked row requires both a live result and the current position in
that result. Owning and borrowed decoders still see one row at a time.

**Borrowed views (C8).** [`for_each_view`](docs/BORROWED_VIEWS.md)
uses the same cursor and prepared shape checks with a private decoder.
[`view_t<T>`](include/refql/view.hpp) uses `std::meta::define_aggregate`
to generate a distinct type with the C++ names of persisted members.
The original entity metadata still resolves SQL names. The decoder
borrows checked native text and binary bytes through ADL and uses
ordinary codecs for everything else. The callback completes before
the next cursor operation. Use `own` for an independent copy. No callbacks
are stored.

**Allocator-aware materialization (C18).** [PMR helpers](docs/PMR.md)
construct text and BLOB members directly in a caller-supplied memory
resource. The C++20 codecs use the existing checked row readers.
`refql::pmr::materialize` generates an aggregate from the persisted member list
and can copy a borrowed record during its callback. The caller owns
the resource and must keep it alive through record destruction.
An explicit `refql::pmr::memory_resource` argument selects a result decoder and
container at execution. The ordinary and PMR paths share query shape
checks, binding, backend ADL hooks and transaction behavior. A prepared
plan can alternate between them. The driver keeps its parameter storage.
Domain codecs can accept the resource directly. Async jobs borrow the
resource through completion, and retained results extend the required
lifetime.

**Qualified sources (M8a.1).** A [source token](include/refql/query/source.hpp)
combines an entity and a role type. A [query scope](include/refql/query/scope.hpp)
orders these identities and records whether each occurrence is nullable.
Qualified references must match a source exactly. An unqualified member
requires a unique occurrence of its entity. A single-source query preserves
these checks through predicates, ordering, projection and dynamic conversion.

The compiler resolves typed columns to zero-based source and persisted
field indexes. At execution the scope calls `describe_table` through ADL
for each source. The SELECT description borrows this array during
`execute_select` or `open_select`. SQLite chooses its own SQL aliases.
See the [source contract](docs/SOURCES.md).

**Foreign-key joins (M8a.2).** Each call to `inner_join` or `left_join`
introduces one source identified by its entity and role. A named type
or an inline `tag<>` distinguishes occurrences of the same entity.
The [join plan](include/refql/query/join.hpp) resolves a referencing
column and its annotated target to a pair of column indexes in the
extended scope. An explicit parent token can disambiguate a reverse join.
The backend receives a flat span of comparisons through both SELECT paths.
The first comparison introduces a source. Each continuation adds an AND
term to that same ON clause. Prepared queries compare the entire list.

The compiler checks every predicate leaf against the query scope, so a
single Boolean expression may span multiple roles. A LEFT JOIN makes the
new source nullable. NULL tests on qualified fields check the effective
nullability in that scope. Scalar and tuple projections decode by position,
wrapping required members from nullable sources in a single optional.
These queries require explicit projections. See [foreign-key joins](docs/JOINS.md).

**Relationship loading (M23).** [Includes](docs/RELATIONSHIP_LOADING.md)
describe a finite tree of reads. The common planner takes ownership of
prepared handles and query shapes, then executes each edge over all its
parents in bounded batches. It assembles tuples or named aggregates from
owned rows. The C++20 drivers receive positions, match columns and query
descriptions through ADL. Each driver applies its parameter limits and
binding rules. A junction is an ordinary join inside a child read. The
database performs equality comparisons and returns association positions,
so grouping needs no C++ key hashing or collation emulation. Root pages
finish before child statements run on the same connection.

**Relationship predicates (M24).** [Filters and counts](docs/RELATIONSHIP_PREDICATES.md)
reuse M23 paths. A predicate node indexes an owned relationship description
with ordered correlation pairs, static source metadata, joins and nested
predicates. Projected and ordered counts each have their own sequence of
descriptions. Only operands cross the value binder. Existing ADL overloads
receive the enclosing SELECT or mutation. Both C++20 drivers validate the
tree recursively and render each subquery in a fresh alias scope. A test
can filter a parent, an included child or a mutation without allocating
any child result rows.

**Joined projections and runtime composition (M8a.3).** The compiler
checks a named projection's explicit output assignments for completeness,
uniqueness and exact types. The common decoder reads in selection order
and assigns each value to the designated reflected member. This works
even when several roles expose the same persisted names.

Calling `.dynamic()` preserves the join plan in the builder type. Its
predicates own a variant per operand, indexed first by source and then
by field. The binding callback visits each value in placeholder order.
Single-source predicates retain their original field variant.

For runtime selections the scope enumerates persisted columns in source
order. A checked selector keeps the resulting index. The backend still
receives the original source and field coordinates. The owning row uses
that index as its variant alternative, preserving effective nullability
and distinguishing repeated roles. Eager and streaming reads share the
decoder. See [joined queries](docs/JOINED_QUERIES.md).

**Ungrouped aggregates (M8b.1).** The [aggregate factories](include/refql/query/aggregate.hpp)
constrain operand types and deduce the result type independently of the
database. The projection checks source membership and rejects mixed
aggregate and bare selections. A projection term carries a field reference,
an aggregate kind and the input type needed for checked value operations.
Row counts have no field operand. Both execution paths decode the results
by position through ADL. Counts are signed 64-bit. Other operations return
a single optional layer because even a required field can have empty input.

SQLite generates native aggregate expressions. A direct-only function
checks the input to extrema, sums and averages within the same statement.
The aggregate FILTER keeps the column's collation and fails on malformed
values before permissive numeric conversion. This adds per-value work.
See [aggregate semantics](docs/AGGREGATES.md).

**Typed grouping (M8b.2).** The [grouped builder](include/refql/query/group.hpp)
owns its input query. Its scope extends the source scope with a compile-time
array of grouping keys. Comparing resolved source and field indexes keeps
roles distinct and catches duplicate keys. The same test applies to bare
columns in explicit projections, HAVING leaves and ordering. Aggregate
operands use the original source scope. A statically grouped builder exposes
typed positional and explicit named projections. This prevents accidental
full-entity decoding even with just one source.

Typed grouping keys have static storage. Ordering and HAVING nodes belong
to the grouped builder. A dynamic WHERE can contain a variable-length
list, so the builder numbers HAVING operands after the actual WHERE
operands. It retains typed values in the expression tree. The two
trees share a binding order and have independent roots. Ordering and paging apply to groups. See [grouping](docs/GROUPING.md)
and the [backend description](docs/BACKENDS.md#grouping-and-having).

**Runtime grouping (M8b.3).** A runtime grouping scope owns a vector of
resolved source and field coordinates. The input query determines which
selectors are compatible. Construction rejects empty and duplicate key
lists. The same grouped builder supports typed aggregate expressions and
checked dynamic predicates. It numbers each predicate's operands after
the previous clauses. Before ADL dispatch, the common layer checks bare
fields in ordering, projection and HAVING against the actual keys.

The [dynamic group projection](include/refql/query/dynamic_group.hpp)
expands `refql::group_keys` into one output column per key. A shared
dynamic row decoder reads those columns in order. The typed tuple
decoder starts at the next output position for any aggregates. A change
in key count or type therefore leaves the C++ result type stable for a
given source scope and aggregate list. The cursor owns the projection
metadata needed after opening. The M8b.2 backend request already
represents this shape. See [runtime grouping](docs/DYNAMIC_GROUPING.md).

**Shared infrastructure.**

```mermaid
flowchart TD
    S[Static expressions + runtime operands] --> L[Query description and binding callbacks]
    D[Dynamic builder + validated runtime fields] --> L
    M[Reflected entity metadata and codecs] --> S
    M --> D
    M --> L
    S -->|.dynamic| D
    Q[Source scope and qualified fields] --> L
    J[Ordered foreign-key joins] --> L
    J --> D
    P[Typed or runtime-selected projection] --> L
    A[Aggregate terms] --> P
    L --> B[ADL execute_select]
    L --> C[ADL open_select]
    C --> N[Result set with native cursor]
    N -->|next_row| R[Projection decoder]
    B -->|read callback| R
    R --> V[Entity, scalar, tuple, named record or dynamic row]
```

Both builders keep values independent of connections. One-shot execution
prepares a fresh SQLite statement or sends one PostgreSQL parameterized
query. [C4 prepared SELECTs](docs/PREPARED_SELECT.md#dispatch) let the caller
retain a move-only operation. The common template uses ADL first on the
connection for preparation and then on the handle for execution or opening
a cursor. The backend implements each overload. The common layer checks
the query type and runtime structure before reusing the statement. There
is no implicit cache or automatic retry.

Acceptance criteria: static runtime operands, dynamic optional predicates, runtime column selection, safe parameter ownership and equivalent hand-written SQL results; grouped projections and runtime-varying key types must have explicit tested semantics before advertising their support.

**[Relational composition (M13)](docs/RELATIONAL_QUERIES.md).** Complete
queries own their branches and operands. During dispatch the common
layer borrows each leaf's source and projection metadata and passes the
tree through the same SELECT operations. Compiled backends assign aliases
by scope and numbered parameters by branch. Runtime field choices use
the same scope and type rules as typed tokens.

Insert commands dispatch through `prepare_insert_handle`. Mutations with
RETURNING reuse the prepared handle's row reader and the existing projection
decoders. Count-only writes use its affected-row operation. The application
controls rollback if decoding fails after a write.

**[CTEs and windows (M14)](docs/ANALYTICS.md).** The source role
distinguishes a statement-local definition from a mapped relation.
The common layer validates dependency order, supplies the output
record's metadata and visits definition operands before body operands.
Aliases preserve the definition identity. The compiled SQL renderer
allocates statement-local names and resolves references in lexical scope.

Window projections retain typed function results and own their operands.
The SELECT description borrows partition, ordering and frame metadata
only during dispatch. Both the connection and prepared handle overloads
are selected by ADL in common code. A prepared compound operation checks
runtime correlation fields and the structure of every leaf, including
window specifications, before binding new values.

## 8. Schema lifecycle

Separate schema generation from schema migration. Creating a table for a new database can be derived from entity metadata, but changing a C++ struct does not authorize destructive modification of existing data.

- Generate explicit `CREATE TABLE` and index statements for the supported model.
- Use [M4.2 validation](docs/VALIDATION.md) to compare the same metadata and codec types with SQLite's live schema. The compiled inspector in `refql::sqlite_mapping` decodes metadata rows through M3. It reports drift separately from database errors.
- M9 adds `validate_schema<Ts...>` in [common headers](include/refql/schema.hpp). It inspects the requested mappings in order and opens no transaction. M12 extends this to mixed tables and views through `validate_table<T>` and `validate_view<T>`.
- [M12](docs/RELATIONS.md) shares savepoint semantics between the C++20 drivers. Each move-only guard owns one mark and observes the connection through a weak pointer.
- Common reflection resolves unquoted persisted identifiers. Named projections supply the columns of explicit CREATE VIEW operations. ADL selects the backend renderer and catalog queries. Logical references use the join planner without adding constraints to generated schemas.
- M10 adds a [PostgreSQL inspector](src/postgres/validation.cpp) over `pg_catalog`. Its binary codecs require matching physical types even in compatible mode. Generated operations target the public schema.
- The SQLite driver owns [transaction modes](docs/SQLITE.md#transactions) and an explicit [foreign-key scan](include/refql/sqlite/integrity.hpp) of stored rows. These C++20 operations work without mapped records. Scanning is independent of validating the schema and enabling enforcement.
- Applications own version storage, migration steps, transaction boundaries and the decision to replace disposable data. The [maintenance example](docs/MAINTENANCE.md) uses stable table and column annotations across a C++ rename. No migration runner or history table belongs to the library.

## 9. Backend extension strategy

[M5 dispatch](docs/BACKENDS.md) selects ordinary backend functions using
argument-dependent lookup on the concrete connection. Reflected C++26
templates supply synchronous, type-erased callbacks to compiled operations.
A test-only memory backend exercises the same insert and list templates
without SQLite. The [PostgreSQL backend](docs/POSTGRES.md) uses exactly the same request types.

Portable concepts include entity metadata, many query expression nodes, and common value semantics. SQL syntax, type mapping, placeholder spelling, generated keys, migrations, transactions, full-text search, concurrency, error codes, connection handling and extensions differ. Keep capabilities explicit and offer backend-specific escape hatches.

The compiled SQL backends share [private helpers](src/sql/select.hpp) for
validating SELECT trees and rendering quoted fields, joins and predicates.
The common builders generate semantic nodes without SQL text. Placeholder syntax,
aggregate conversion, paging, execution and cursor lifetime belong to the
backend. A PostgreSQL stream owns the session's active result exchange until
drained. SQLite can interleave independent statements on one connection.
The [shared tests](tests/shared/) exercise both through ADL.

[M15](docs/SQLITE_NATIVE.md) keeps connection configuration, native storage
handles, callback ownership and optional extensions in the compiled SQLite
driver. A backup exclusively reserves the destination until finalization.
Subscriptions retain the connection and use stable callback addresses
across moves. Two C++26 conveniences resolve BLOB field names and send
the existing SELECT description and operand visitor to SQLite for query
plans. Neither requires new common requests.

[M16a–M16g](docs/POSTGRES_NATIVE.md) keep session options, notices,
cancellation, notifications and query plans in the PostgreSQL driver.
Cancellation uses a separate libpq handle. A listener reserves one idle
session for its lifetime. The reflected plan overloads reuse the existing
read description, SQL renderer and operand visitor. The common error
can own backend diagnostics without depending on libpq or retaining a
result buffer.

[M16h–M16q](docs/POSTGRES_NATIVE.md#native-values) store the mapping schema
on the connection. SQL generation uses its quoted prefix and catalog
lookups bind the original name. Native codecs share the binary parameter,
row and schema contracts. General COPY and pipeline calls reuse the
existing bulk protocol handling. A large-object descriptor reserves the
session so transaction and savepoint cleanup cannot invalidate it mid-call.
No native operation introduces a new common ADL request.

## 10. Repository shape

```text
.
├── CMakeLists.txt
├── Dockerfile
├── README.md
├── AGENTS.md
├── ARCHITECTURE.md
├── ROADMAP.md
├── docs/DECISIONS.md
├── include/refql/
│   ├── crud.hpp
│   ├── operations.hpp
│   ├── metadata.hpp
│   ├── reflection/
│   ├── schema.hpp
│   ├── query/
│   ├── postgres/
│   └── sqlite/
├── src/
│   ├── postgres/
│   ├── sql/
│   └── sqlite/
├── tests/
├── examples/
└── benchmarks/
```

Create directories as their implementations arrive. No need for empty modules, a separate utility library, or a header-only constraint. CMake targets should expose only necessary dependencies and distinguish experimental reflection components from native wrappers where helpful. The [CMake package](docs/PACKAGING.md) exports the common headers and
one target group per installed backend. Each backend keeps separate
C++20 driver and C++26 schema binaries. Consumers request the components
they use so installing both engines leaves dependency discovery independent.

## 11. Performance and observability

The optional [benchmark suite](benchmarks/) compares typed reads and
writes against SQLite C and libpq calls on matching fixtures. It separates
statement reuse from per-call preparation or parameter submission.
The [measurement guide](docs/BENCHMARKS.md) records transaction boundaries,
runtime samples, client memory and consumer compilation costs. The two
engines share workload definitions and keep their native command paths
separate. Benchmark, example and documentation dependencies stay outside
the public target interfaces.

A record decoder can reuse its column layout for one execution of a
stable result. A buffered backend can announce its exact row count before
materialization. Row access checks the owner's weak lifetime token before
using a borrowed address. This relies on serialized access including owner
destruction. SQLite also checks the statement generation. Field codecs
continue to validate each value. The SQL backends traverse validated
tree edges iteratively and append predicates into the final SQL.

[Prepared CRUD](docs/CRUD.md#preparing-an-operation-for-reuse) keeps the
backend handle in a move-only typed operation. ADL selects preparation
on a connection and execution on a handle. Reusing the operation is
explicit and never opens a transaction or populates a global cache.

Make failure context useful without logging parameter values or sensitive application data by default.
