# Backend operations and ADL

The application includes `<refql/crud.hpp>` and the backend header it uses,
such as `<refql/sqlite.hpp>`. The common [CRUD functions](CRUD.md) know the
entity type. The compiled operations know how to store and retrieve its values.

```mermaid
flowchart TD
    app["Application entity and connection"]
    subgraph common["refql · common headers"]
        api["insert · find · update · list · erase · select"]
        meta["entity_descriptor&lt;T&gt; · key_type_t&lt;T&gt;"]
        req["Statement trees, table symbols and operation callbacks"]
        adl{"ADL at compile time"}
        api --> meta --> req --> adl
    end
    app --> api
    subgraph sqlite["librefql-sqlite · compiled C++20"]
        op["sqlite::execute_insert and peers"]
        stmt["sqlite::connection · statement · row_view"]
        op --> stmt
    end
    adl --> op
    stmt --> lib["SQLite C library"]
    subgraph postgres["librefql-postgres · compiled C++20"]
        pg["postgres::execute_insert and peers"]
        params["postgres::connection · parameter_list · row_view"]
        pg --> params
    end
    adl --> pg
    params --> pq["libpq"]
    adl -. test only .-> memory["memory::execute_insert · execute_list"]
    memory --> data["vector of strings"]
```

## Statement trees and binary compatibility

Rebuild drivers and their clients together for M28. The
[C++20 statement header](../include/refql/sql/ast/statement.hpp) supplies
the canonical types. The [compatibility header](../include/refql/query/description.hpp)
keeps the existing request type names as aliases. There is one representation
on both sides of ADL. Record operations can still accept table symbols and
a writer or reader. The SQL drivers group these symbols, operation kind,
row count and key policy in an `ast::record_statement` for rendering.

For a low-level producer, append actions to `refql::predicate_tree` or
`refql::value_program` to establish the edges. A manually populated array
of operations with children now needs valid relative links. Call
`relink()` after directly editing a node's arity. Use `column_ref::computed`
when testing for an expression reference. The two column coordinates are
now 32-bit and constructing a reference from `std::dynamic_extent` still
selects the reserved source. See [generated statements](AST.md#generated-statements)
for traversal, lifetimes and storage.

Custom drivers that inspect arithmetic need a source change. M28 removes
`calculation`, `arithmetic_op` and the separate simple arithmetic renderer.
A computed projection has `term.computed()` and its checked result domain
in `term.domain`. Read `query.expressions[term.value_index]`. For a related
count use `query.projected_counts[term.value_index]`. A window reads
`query.windows[term.window_index]` and can also have a computed input.
These child indexes are zero-based, local to the corresponding span.
Validate their bounds and order before following them. Ordinary field
references still use `term.column`.

## From a call to a compiled function

1. The caller instantiates `refql::insert(db, note)`. C++26 reflection finds
   the persisted members and key. The backend's `describe_table(db,
   std::type_identity<T>{})` checks the mapping and provides ordinary metadata.
2. The template creates two local lambdas. One visits the fields and calls
   `bind_value`. The other decodes the returned key with `read_value<K>`.
   An `if constexpr` inside the expansion statement omits a generated key
   even during compilation of the writer.
3. The template calls `execute_insert(db, {table, write, read_key})` unqualified.
   Argument-dependent lookup (ADL) finds overloads in the connection's
   namespace. For SQLite the selected declaration is equivalent to

   ```cpp
   namespace refql::sqlite {
   result<void> execute_insert(connection&, insert_request<statement, row_view>);
   }
   ```

4. The compiled [SQLite implementation](../src/sqlite/crud.cpp) builds its
   own SQL, prepares one native statement and invokes the callbacks. The
   ordinary function signature is the same for every application entity.
   The caller receives a typed `result<key_type_t<T>>`.

ADL predates C++17. Reflection supplies the member sequence and types that a
C++17 implementation would otherwise need to register. All runtime operands
stay ordinary C++ values. Backend selection uses the static connection type.
The generic interface requires neither a base class nor virtual dispatch.

## Reuse and result layout

The optional ADL hook `prepare_crud(connection, table, kind)` returns
a backend handle. Common typed wrappers keep that handle and static
table metadata. Execution selects the same `execute_*` request signatures
by ADL on the handle. Application objects and callbacks remain local to
each call. SQLite and PostgreSQL own all SQL generation and native cleanup.

A buffered backend can call `request.reserve(count)` before delivering
list or eager SELECT rows. The hint borrows its destination and defaults
to a no-op. PostgreSQL uses the buffered row count. SQLite stepping and
both streaming paths issue no count query. A backend with a stable column
layout can implement `read_mapped_record<T>(row, layout)` to initialize
and reuse an execution-local column map. Other readers continue to use
`read_record<T>(row)`. Rebuild compiled backends and consumers together
after the request and row-view layout changes.

### Prepared SELECTs

The [dispatch diagram](PREPARED_SELECT.md#dispatch) places both unqualified
calls in common templates. First, `prepare_select_handle(connection,
description)` returns a backend handle. For subsequent calls, ADL on
that handle selects `execute_select(handle, request)` for eager and batch
results, or `open_select(handle, request)` for a stream. The ordinary
request types and callback lifetimes apply. A backend can implement
preparation without implementing streaming.

### Bulk inserts and raw decoding

For [bulk inserts](CRUD.md#bulk-inserts), ADL finds `bulk_insert_limit`
for the maximum group size, `prepare_bulk_insert` for one statement shape
and `execute_bulk_insert` on either a connection or a prepared handle.
Each synchronous `bulk_insert_request` describes one group. Call its
writer once, then its key reader once for every returned row. The common
layer checks the count and restores input order for supplied keys.

The common templates interpret [grouping policies](CRUD.md#choosing-a-group-size).
`bulk_insert_limit` remains the hard capacity in rows. For `batch_size{}`
only, ADL can also supply `preferred_bulk_insert_size(db, table, output)`,
returning a positive `std::size_t` in rows. The third argument is
`bulk_output::keys` or `bulk_output::count`. Without this hook the preference
is 128. A caller-specified maximum bypasses the preference. The common
layer applies the hard limit and any key correlation limit in all modes.
Reusable plans keep the resolved width and prepare each distinct shape once.

For [count-only inserts](CRUD.md#when-only-the-count-matters), ADL selects
the overloads of `bulk_insert_limit` and `prepare_bulk_insert` that accept
`bulk_output::count`. The common layer calls `execute_bulk_insert_without_keys`
on the connection or prepared handle with a `bulk_count_request<Writer>`.
The request borrows only a writer. Return the affected row count for that
group, even when it differs from the number of inputs. The original
key-returning overloads remain available independently.

For ordered generated-key insertion on [SQLite](ROWID_KEYS.md) and
[PostgreSQL](PIPELINED_INSERTS.md), the common
overloads call `prepare_ordered_insert(db, table, policy, use)` via ADL.
`ordered_use` distinguishes immediate execution from reusable preparation.
ADL on the returned handle selects `execute_ordered_insert(handle, request)`.
The synchronous `ordered_insert_request` provides the total input count,
an indexed writer and a key reader. Each `indexed_input` pairs a zero-based
input index with a fresh binding sequence starting at slot one. Return one
key per input, in input order, or report failure. PostgreSQL uses a
`row_view` from each command. SQLite's rowid policy delivers a
`rowid_result` with a single signed 64-bit value at column zero. The
common reader uses the existing `read_value` customization for both.

Backend-specific [policy sets](POLICIES.md#extending-a-backend) use the same
two calls. Accept only the complete sets supported by the operation.
Resolve options by type in the backend header and pass a concrete
configuration to the driver. The existing individual-policy overload
continues to work independently.

For [bulk updates and erases](CRUD.md#bulk-updates-and-erases), ADL finds
`bulk_change_limits(db, table, kind)` and
`prepare_bulk_change(db, definition, kind, count)`. The first reports a
hard row limit and an automatic preference. The second receives the full
backend table definition so PostgreSQL can type the VALUES parameters.
ADL on the prepared handle selects `execute_update` or `execute_erase`.
The common writer numbers slots consecutively for each group. Each update
binds non-key columns in persisted order followed by the key. An erase
binds just keys.

For a nonempty one-shot call fitting one group, an optional ADL
`direct_bulk_change(db, definition, kind, count)` can return a synchronous
handle. It borrows the connection and metadata and accepts the same
`execute_bulk_find`, `execute_update` and `execute_erase` callbacks as
a prepared handle. PostgreSQL uses this to send one parameterized request.
Without the hook, for multiple groups, and for explicit preparation,
the common layer uses `prepare_bulk_change`.

A backend-specific update strategy requires an ADL overload of
`prepare_bulk_update(db, definition, count, options, std::type_identity<Key>{})`.
The key type lets the backend constrain the strategy at compile time.
The common layer applies the group size and forwards the complete policy
for each shape. An optional `direct_bulk_update` with the same arguments
serves one-shot calls fitting a single group. Both use `execute_update`.

[Bulk lookups](CRUD.md#bulk-lookups) use the same capacity and preparation
hooks with `crud_operation::find`. ADL selects `execute_bulk_find` on
the returned handle. Invoke the `bulk_find_request` writer once per group
and the reader once per key, in input order. Pass a `lookup_row` containing
a borrowed row pointer for a hit or a null pointer for a miss. Propagate
the first failure. The common layer checks the result count.

For a backend-specific lookup policy, ADL must find
`prepare_bulk_find(db, definition, count, options)` accepting the entire
policy. The common planner applies `batch_size` before passing the full
and tail counts separately. A matching `direct_bulk_find` with the same
arguments can serve a single one-shot group. Without that hook, use the
policy-specific prepared path. Both handles use `execute_bulk_find` as
above. See the [PostgreSQL overloads](../include/refql/postgres/operations.hpp).

For [mutations](MUTATIONS.md), the common layer calls `execute_mutation`
on the connection, or `prepare_mutation_handle` on the connection and
`execute_mutation` on its returned handle. A `mutation_description` borrows
the table, ordered target indices and predicate nodes and records the
operation and explicit whole-table choice. A `mutation_request` adds the
writer. Bind target values first, then consume predicate values in SELECT
order. Return a direct affected count. No backend retains these borrowed
spans or callbacks. See the [non-SQL dispatch test](../tests/query/range.cpp).

For [streamed inserts](BINARY_COPY.md), ADL finds
`prepare_streamed_insert(db, definition, policies)` and
`execute_streamed_insert(handle, request)`. The common indexed writer
starts each row at slot one. Return the final affected count and keep
all native protocol state in the backend. The [in-memory adapter](../tests/crud/dispatch.cpp)
exercises both paths without SQL.

A raw [record decoder](MAPPING.md#reusing-a-raw-record-decoder) can span
executions. Backends opt into layout reuse by providing both
`read_mapped_record` and `change_record_source(row, source)`. The latter
updates a weak owner and optional execution number, reporting whether
the layout needs to be resolved again. Other backends fall back to
`read_record` for each call.

## Request contract

[CRUD requests](../include/refql/operations.hpp) contain a copy of
[table metadata](../include/refql/metadata.hpp). SELECT requests carry a
description with a borrowed span of sources. Names and columns refer to
static descriptor storage. Both kinds of requests borrow callbacks. The
callback wrapper stores a pointer to a named callable and a matching
invocation function. It uses no heap allocation and works in C++20.
Each invocation is an indirect call.

A backend must finish synchronously and never retain the request, callable,
writer arguments or row views. Propagate callback failures. The caller owns
the input record and collects decoded keys and records by value. A backend
chooses its own writer and reader types. Binding slots start at one.

| Operation | Input | Successful output |
|---|---|---|
| `execute_insert` | Persisted fields in order, omit generated key | Invoke `read_key` once with key at column zero |
| `execute_find` | Key at slot one | Invoke `read` zero or one times |
| `execute_list` | Table metadata | Invoke `read` once per record |
| `execute_update` | Non-key fields in order, key last | Direct affected-row count |
| `execute_erase` | Key at slot one | Direct affected-row count |
| `execute_select` | Sources, joins, projection, WHERE, grouping, HAVING, ordering, bound values and paging | Invoke `read` once per matching result row |
| `relationship_capacity` | Connection | Maximum number of bind parameters for an include statement |
| `prepare_relationship` | Matching table and `relationship_request` | Prepare a batch returning projected values followed by a zero-based parent position |

M8a.1 and M8a.2 change the SELECT request layout. Rebuild compiled backends and
update both SELECT overloads. Replace `request.table` with
`request.query.sources[0].table` after checking the source count.
Each predicate leaf, sort term and projection term has a `column` with
zero-based `source_index` and `field_index`. Check both before indexing.
The source span lives only for the synchronous call. The C++20 backend
receives ordinary metadata and chooses any required internal aliases.
See [qualified sources](SOURCES.md).

The new `request.query.joins` span contains one `join_term` per additional
source. Entry `i` introduces source `i + 1` and connects it to a previous
source. The `foreign_key` and `target` coordinates always follow the
annotation, even if the referencing source comes second. The `kind`
determines whether to keep unmatched rows from the existing sources.
These equality conditions consume no parameter slots.

For [joined queries](JOINS.md), require an explicit projection. Use the
source index to qualify every field, including filters and ordering.
Decode by output position because names may repeat across sources. The
common decoder requests optional values for columns introduced by a left
join. SQLite validates endpoints against the referenced table and column.
Backends without join support should reject the request before reading
rows. The [C++20 test backend](../tests/query/range.cpp) demonstrates this.

[Typed](QUERY.md) and [dynamic queries](DYNAMIC.md) use the same callback
wrapper and ADL dispatch. Parameter slots start at one. A comparison
consumes one slot. An `in` node consumes `operand_count` consecutive slots
starting at `operand_index`. An empty list has both fields zero and evaluates to false. NULL tests and
Boolean operators take no slots. Paging values follow predicate operands,
limit first. SQLite checks the total against the connection's variable limit.

`column_metadata::integer` records whether the reflected member has a
built-in integer value type, including the underlying type of an optional.
It defaults to false for manually supplied metadata. PostgreSQL uses it
with nullability and the key position to recognize expanded page predicates.
Rebuild compiled backends and consumers together after this descriptor change.

The C6.1 `after_order` predicate compares the ordered fields as a single
row against `operand_count` consecutive values starting at `operand_index`.
Get the columns from `select_description::ordering`. They belong to one
ungrouped source and end with the primary key. Compare strictly greater
for ascending order and strictly less for descending order. Both builders
emit this node only for a uniform direction and non-nullable fields.
Backends can implement the equivalent lexicographic test or reject the
unsupported operation before execution. The ADL entry points are unchanged.

Dynamic binding visits a variant containing each persisted field's
underlying value type. The writer must support those types and signed
64-bit paging values. The dynamic query owns its predicate and ordering
storage during the call.

[Typed projections](PROJECTIONS.md) add a span of `projection_term` to
`select_description`. Rebuild compiled backends with the updated layout.
An empty span requests the complete record for one ungrouped source. Otherwise the
backend returns the indicated expressions in order or reports an unsupported
selection. Preserve persisted names for plain columns. Each field index
addresses the original source table. Filtering and ordering still use that table's full metadata.
Projection terms consume no binding slots. The common decoder calls
`read_value<V>(row, position)` for scalar and tuple elements using zero-based
output positions, or `read_record<R>(row)` for a named result. Both calls
use ADL. The projection span refers to static storage for M7a.

[Runtime-selected projections](DYNAMIC_PROJECTIONS.md) use the same request.
The span borrows the projected query's vector of field indexes. The common
decoder selects a checked `read_value<V>` function for each requested
column and stores the result by persisted index in an owning variant.
The backend reader must support all persisted member types because any
member can be selected. Only selected columns are read at runtime.

[M8a.3 joined projections](JOINED_QUERIES.md) preserve the M8a.2 request
layout. Explicit output assignments use positional `read_value<V>` calls
and reflected member assignment in the common decoder. Runtime projections
borrow a list of source and field coordinates. The reader must support
the effective column types across all sources, including optional values
for left joins. Runtime predicates own their operands and deliver the
unwrapped values through the same writer. Neither output member names
nor role types enter the backend request.

The [C++20 range test](../tests/query/range.cpp) handles a bounded interval
without SQL or reflection.

Readers supply `read_record<T>` for complete records. SQLite reuses its
checked mapping and codecs. The [in-memory test](../tests/crud/dispatch.cpp)
demonstrates insert and list with a [separate C++20 translation unit](../tests/crud/memory.cpp),
a text-only writer and no SQLite linkage.

Schema operations use the same lookup rule. SQLite extends `table_metadata`
with its codec type names in `table_definition`. The compiled
`execute_create_table` and `execute_validate_table` overloads consume that
definition. CRUD takes only the common part. The SQLite schema preview,
native handles, transactions and raw SQL remain backend-specific.

M9 [multi-table validation](MAINTENANCE.md) calls `validate_table<T>`
once per requested entity until an inspection error. It uses the same
`describe_table` and `execute_validate_table` operations. The
[dispatch test](../tests/schema/dispatch.cpp) exercises this without SQLite.
Transaction modes and the stored foreign-key scan are SQLite driver APIs.

## Aggregate projections

M8b.1 extends `projection_term` in the [C++20 description](../include/refql/query/description.hpp).
Rebuild compiled backends. Both `execute_select` and `open_select` receive
the same ordered projection span and writer as before. Check the
`aggregate` discriminator before reading a column.

| Kind | Input contract |
|---|---|
| `none` | Plain field at `column`, no aggregate input type |
| `count_rows` | Count all matching rows, including unmatched left joins. Ignore the default column. |
| `count` | Count non-NULL occurrences at `column`. No value conversion is needed. |
| `minimum`, `maximum`, `sum`, `average` | Validate non-NULL values against the `input` domain and aggregate the referenced column |

An ungrouped summary consists entirely of aggregates. A plain aggregate
consumes no binding slots. For a program with a `reduction` leaf, read
the corresponding condition's aggregate term and nested programs. An
expression argument comes first when present, followed by the optional
filter. Both use the input row scope. Apply filters
before aggregation and output paging afterward. Return one row even
for empty inputs unless paging suppresses it. Report unsupported operations
explicitly. The common decoder uses `read_value<V>` by output position for
all [aggregate result shapes](AGGREGATES.md), including named assignments.
The independent [range](../tests/query/range.cpp) and
[sequence](../tests/query/sequence.cpp) backends exercise count dispatch.

## Grouping and HAVING

M8b.2 changes the layout of `select_description`, `expression_node` and
`sort_term`. Rebuild compiled backends. Both ADL operations receive
the same [description](../include/refql/query/description.hpp). Reject
unsupported grouping before executing a request.

- `grouping` lists distinct source and field coordinates in key order.
  A nonempty span requires an explicit projection. Bare fields in that
  projection, HAVING or ordering must belong to the key set.
- `predicate` filters input rows. `having` filters groups. Evaluate the
  two linked predicate trees independently. Each comparison leaf and sort
  term exposes `expression()` with the same aggregate and input domain
  as a projection term. Aggregates in predicates or ordering require
  grouping and are forbidden in WHERE.
- A key with source `column_ref::computed` indexes `key_expressions`.
  Render every `group_key` reference with the same numbered parameters.
  Window partition and sort expressions use the same source marker in
  the local window's separate expression list.
- Number parameters continuously from one. Visit the projection, WHERE,
  computed keys, HAVING, ordering, limit and offset in that order.
  A stored expression in HAVING indexes `having_expressions`.
  Rebuild compiled backends for these M25 description changes.

The [C++20 range backend](../tests/query/range.cpp) checks the description
and bound values before reporting unsupported grouping or calculations.
The [ADL test](../tests/query/dispatch.cpp) passes the same nested arithmetic
through a typed query on a connection and a runtime-selected query on a
prepared handle. Both send the same linked scalar nodes and bind the
projection parameters before the range and limit.

The [SQLite implementation](../src/sqlite/query.cpp) validates key references
and reuses the aggregate renderer for all three expression positions.

For writes, `mutation_description::inputs` replaces `calculations`.
Each `assignment_input` selects a bound parameter, a column of a conflict
row image, or a scalar tree at `assignment_expressions[expression_index]`.
An empty input span means every assignment takes a parameter. Both insert
and mutation statements borrow `returning_expressions` as scalar views.
Use the RETURNING projection's `value_index` to access them. Bind the input or SET values first, then any WHERE operands and
finally RETURNING. Async command preparation uses the same ADL operation
on a worker connection.

[Runtime grouping](DYNAMIC_GROUPING.md) in M8b.3 keeps the M8b.2 request
layout. A selection starting with `refql::group_keys` sends the resolved
key columns in grouping order followed by the aggregate terms. The common
decoder collects the leading columns into a dynamic row and decodes each
aggregate at its actual output position. The backend sees ordinary column
and aggregate terms. It must support the effective types of all selectable
keys, including nullable columns on the right of a left join.

## Cursor operations

[`stream(db, query)`](STREAMING.md) requires a backend opening operation.
The eager `execute_select` request stays available independently. The
[range backend](../tests/query/range.cpp) implements only eager execution
and the [sequence backend](../tests/query/sequence.cpp) only streaming.

| ADL operation | Contract |
|---|---|
| `open_select(connection&, open_select_request<Writer>)` | Return `result<Cursor>` after preparation and binding. |
| `next_row(Cursor&)` | Return `result<std::optional<Reader>>`. An empty optional means completion. |
| `close_cursor(Cursor&)` | Release the cursor and return `result<void>`, including cleanup failures. |

If a caller supplies a stream policy, the common layer requires
`open_select(target, request, options)` through ADL on the connection
or prepared handle and the whole policy. Store any settings needed for
later steps in the cursor. The two-argument opening operation still
handles calls without a policy.

The opening request contains the same SELECT description and write
callback as eager SELECT. It has no read callback. Consume the writer
synchronously and own any required data before returning. The cursor must
be movable and release resources without throwing on destruction, including
when abandoned before the first read. The common result set owns the
decoder. It converts each backend reader to an owning row before advancing.
For [borrowed views](BORROWED_VIEWS.md) the common layer keeps the cursor
private. To support `std::string` or `std::vector<std::byte>`, provide
`read_view_value<T>(const Reader&, int)` through ADL. Here `T` is the
original column type including optionality. Return a checked result
containing a string view or read-only byte span with matching optionality.
The bytes must stay valid through other column reads and the visitor.
Other columns still go through `read_value<T>`. Full records and named
outputs use the reader's column count and names to resolve the layout
once per cursor.

A reader may borrow storage until the next cursor operation.

The connection type selects `open_select`. The returned cursor type
selects `next_row` and `close_cursor`. SQLite returns its existing statement.
The [compiled overloads](../src/sqlite/query.cpp) share statement opening
between eager and lazy reads, and delegate stepping and cleanup to
`statement::step` and `statement::finalize`.

## PostgreSQL integration

[PostgreSQL](POSTGRES.md) binds into a `parameter_list` owned by the
[compiled operation](../src/postgres/crud.cpp). The writer is independent
of a live prepared statement. PostgreSQL uses binary values and type OIDs,
where SQLite binds directly to its statement. Both default to `RETURNING` and the
same callback for the inserted key. A PostgreSQL `table_definition`
adds physical types to the common metadata for DDL and inspection.

The [PostgreSQL SELECT overloads](../src/postgres/query.cpp) buffer eager
results or use libpq single-row or [chunked mode](STREAMING.md#postgresql-chunked-streaming)
for a cursor. The cursor holds the
session and one result at a time. Its opening call copies operands into
libpq before returning. Closing drains unread results, releases the session
and performs deferred cleanup. Server errors can surface on a later read
or during close. See the [stream tests](../tests/postgres/streaming.cpp).

## CMake boundaries

| Target | Contents |
|---|---|
| `refql::refql` | Common headers and C++26 reflection settings, also available as `refql::reflection` |
| `refql::sqlite` | C++20 driver and compiled CRUD and query overloads in `librefql-sqlite` |
| `refql::sqlite_mapping` | SQLite schema generation and validation plus common headers and SQLite driver |
| `refql::postgres` | C++20 driver and compiled CRUD and query overloads in `librefql-postgres`, linked with libpq |
| `refql::postgres_mapping` | PostgreSQL schema generation and validation plus common headers and PostgreSQL driver |

The [source consumer](../examples/basic/) links `refql::sqlite_mapping`.
The [installed consumer](../tests/package/consumer/) checks the same
target names after [package relocation](PACKAGING.md#verification).
Use a consistent C++ toolchain and standard library across the application
and compiled libraries. There is no plugin loader or stable cross-compiler ABI.
