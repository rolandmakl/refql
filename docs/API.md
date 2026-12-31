# API guide

Choose the driver and mapping targets in the [feature matrix](FEATURES.md).
Include the backend header and the common headers below. The concrete
connection selects the implementation by [argument-dependent lookup](BACKENDS.md).
I/O is synchronous by default. The optional [async pool](ASYNC.md)
runs callbacks on worker-owned connections. Use `<refql/async.hpp>` for C++20
operations, futures and coroutines, and `<refql/async/mapping.hpp>` for
C++26 CRUD and query helpers. The native APIs live in
[`refql::sqlite`](SQLITE_NATIVE.md) and [`refql::postgres`](POSTGRES_NATIVE.md).

For allocator-aware results, include `<refql/pmr.hpp>` and the backend
PMR header. See [execution options](PMR.md#using-a-resource-for-query-results)
and [custom codecs](PMR.md#custom-allocator-aware-codecs).

## Records and tables

| Header or call | Contract |
|---|---|
| `<refql/reflection/record.hpp>` | `record_descriptor<T>` and `visit_fields` include all supported public fields |
| `<refql/reflection/entity.hpp>` | `entity_descriptor<T>` and `visit_columns` describe persisted fields in declaration order |
| `bind_record(writer, object)` | Bind persisted members to an SQLite statement or PostgreSQL parameter list |
| `read_record<T>(row)` | Decode the complete persisted column set by exact name, independent of order |
| [`refql::record_decoder<T>`](MAPPING.md#reusing-a-raw-record-decoder) | `decoder.decode(row)` returns an owning record and reuses the layout within a raw result |
| `refql::create_table<T>(db)` | Create the table and annotated indexes. The caller chooses transaction boundaries |
| `refql::validate_table<T>(db, mode)` | Return a checked schema report. The default mode is exact |
| [`refql::inspect_expressions<T>(db)`](AST.md) | Read and parse defaults and generated formulas. Driver-only callers can supply a table name |
| [`refql::make_expression_tree<T>(expr)`](AST.md) | Convert supported typed fields and scalar expressions to an owning schema tree |
| `refql::validate_schema<A, B>(db, mode)` | Inspect the listed tables and views and collect drift in order |
| [`tx.make_savepoint()`](RELATIONS.md#savepoints) | Move-only guard with reusable rollback and explicit acceptance via commit |
| [`refql::sql_name_of(^^T::member)`](RELATIONS.md#names-and-introspection) | Compile-time persisted identifier, also available for types, objects and typed fields |
| [`refql::create_view(db, query)`](RELATIONS.md#sql-views) | Create an ordinary SQL view from a parameter-free named projection |
| `refql::validate_view<T>(db, mode)` | Check the exposed columns of a mapped SQL view |
| [Catalog inspection](RELATIONS.md#names-and-introspection) | List tables and views, test existence or inspect columns, primary keys, indexes and foreign keys |

Use `[[=refql::table{"books"}]]` on a type and `[[=refql::column{"title"}]]`
on a member to override names. Member policies include `primary_key`,
`indexed`, [`composite_index`](SCHEMA.md#composite-indexes), `unique`, `not_null`, `foreign_key` and `transient`.
Use `std::optional<T>` for nullable members. Schema operations come from
`<refql/schema.hpp>`. Driver-specific operations are found through the
backend header. See [mapping](MAPPING.md), [schema](SCHEMA.md),
[validation](VALIDATION.md) and [maintenance](MAINTENANCE.md).

## CRUD

Include `<refql/crud.hpp>`. For a scalar primary key, `refql::key_type_t<T>`
is the declared C++ member type. A [composite primary key](COMPOSITE_KEYS.md)
uses `refql::composite_key<T>`. Construct either with `refql::make_key<T>(...)`
or copy it from a record with `refql::key_of(record)`. The table shows
success values inside [refql::result](ERRORS.md).

| Operation | Success value |
|---|---|
| `refql::insert(db, object)` | Returned key. Generated key members are omitted and the argument stays unchanged |
| [`refql::insert_many(db, objects)`](CRUD.md#bulk-inserts) | Vector of persisted keys in input order. `prepare_insert_many<T>(db, count)` prepares for repeated batches of exactly that size |
| [`refql::insert_many(db, objects, refql::without_keys)`](CRUD.md#when-only-the-count-matters) | `std::int64_t` affected row count, including zero. Also supported by `prepare_insert_many<T>` |
| [`refql::batch_size{}`, `refql::batch_size{n}`](CRUD.md#choosing-a-group-size) | Automatic or explicit per-statement maximum for matchable supplied keys or with `refql::without_keys`. Omit to keep the 128-row default |
| [`refql::policy_set{option}`, `left \| right`](POLICIES.md) | Store typed options by value. The backend must support the complete set for the selected operation |
| [`refql::insert_many(db, objects, refql::sqlite::rowid_keys{})`](ROWID_KEYS.md) | Generated rowid aliases in input order. Non-empty batches require an explicit transaction. Also supported by `prepare_insert_many<T>` |
| [`refql::insert_many(db, objects, refql::postgres::pipelined{})`](PIPELINED_INSERTS.md) | Ordered generated keys in an explicit transaction. Pass `pipelined{32}` to change the default window of 64. `prepare_insert_many<T>(db, count, policy)` copies the window size |
| [`refql::without_keys \| refql::postgres::binary_copy{}`](BINARY_COPY.md) | Count-only COPY for `insert_many` or `prepare_insert_many<T>` in an explicit transaction |
| `refql::find<T>(db, key)` | `std::optional<T>`, empty on a miss |
| [`refql::find_many<T>(db, keys)`, `prepare_find_many<T>(db, count)`](CRUD.md#bulk-lookups) | One owning optional per input key in order, preserving duplicates. Both accept `batch_size` and PostgreSQL supports [`postgres::lateral_lookup{}`](LATERAL_LOOKUPS.md) |
| `refql::list<T>(db)` | `std::vector<T>` in unspecified order |
| `refql::update(db, object)` | Affected count after writing all non-key persisted members |
| `refql::erase<T>(db, key)` | Affected count, including zero |
| [`refql::update_many(db, objects)`, `refql::erase_many<T>(db, keys)`](CRUD.md#bulk-updates-and-erases) | Total affected count for distinct input keys. Both accept optional `batch_size`. PostgreSQL integer-key updates also accept [`postgres::key_prefilter{}`](KEY_PREFILTER.md) |
| [`prepare_update_many<T>`, `prepare_erase_many<T>`](CRUD.md#bulk-updates-and-erases) | Reusable plans for a positive input count with the same options as their one-shot calls |

For repeated operations use [prepared CRUD](CRUD.md#preparing-an-operation-for-reuse).
The factories `prepare_insert<T>`, `prepare_find<T>`, `prepare_list<T>`,
`prepare_update<T>` and `prepare_erase<T>` take a connection. Invoke
`execute` on the successful operation with the same object or key as above.

See the [CRUD guide](CRUD.md) and [complete example](../examples/crud/main.cpp).

## Queries

Include `<refql/query.hpp>`. Constructing or transforming a query performs
no database work. [Walk through the syntax](QUERY_TOUR.md) or choose a task.

| Task | Main entry points | Guide |
|---|---|---|
| Define scoped sources | `cte<T, Role>`, `as`, `alias`, `recursive`, `with` | [CTEs](ANALYTICS.md#sources-and-dependencies) |
| Rank and calculate across rows | `window`, `dynamic_window`, `partition_by`, `order_by`, `rows_between`, `over` | [Window functions](ANALYTICS.md#window-results) |
| Continue after a record | `keyset()`, `after(last)` | [Keyset pagination](KEYSET.md) |
| Filter, order and page | `select<T>()`, `field<^^T::member>`, `where`, `order_by`, `limit`, `offset` | [Typed expressions](QUERY.md) |
| Compose at runtime | `dynamic_select<T>()`, `dynamic()`, `resolve`, `in` | [Dynamic fields](DYNAMIC.md) |
| Update or erase matching rows | `update<T>()`, `erase<T>()`, `dynamic_update<T>()`, `dynamic_erase<T>()`, `set`, `where`, `all_rows`, `execute` | [Mutations](MUTATIONS.md) |
| Reuse an UPDATE or DELETE | `prepare_update(db, query)`, `prepare_erase(db, query)`, then `execute(query)` on the handle | [Prepared mutations](MUTATIONS.md#reusing-a-statement) |
| Compare fields, calculate values and filter strings | Field operators, `between`, `like`, `contains`, `starts_with`, `ends_with` | [Expressions](RELATIONAL_QUERIES.md#expressions) |
| Filter, project and order by computed values | `coalesce`, `nullif`, `case_when`, numeric `cast<T>`, text and math functions | [Scalar expressions](RELATIONAL_QUERIES.md#scalar-expressions) |
| Project nested arithmetic | Numeric operators, `resolve_as<T>`, checked runtime arithmetic and `as<T>` | [Numeric projections](RELATIONAL_QUERIES.md#nested-arithmetic) |
| Remove duplicates | `distinct`, `count_distinct` | [Distinct values](RELATIONAL_QUERIES.md#expressions) |
| Check cardinality | `exists`, `first`, `one` | [Cardinality](RELATIONAL_QUERIES.md#cardinality-and-composition) |
| Compose queries | `where_in`, `where_exists`, `where_not_exists`, `union_all`, `union_distinct`, `intersect`, `except` | [Composition](RELATIONAL_QUERIES.md#cardinality-and-composition) |
| Prepare an insert command or calculate returned values | `prepare_insert(db, command)`, `returning(expression, ...)`, `returning<R>(into<...>(...), ...)` | [Computed writes](RELATIONAL_QUERIES.md#computed-writes) |
| Update on conflict | `upsert`, `dynamic_upsert`, `excluded`, `resolve_excluded`, `resolve_excluded_as`, `set`, `where` | [Conditional upserts](RELATIONAL_QUERIES.md#conditional-upserts) |
| Write and project changes | `insert(record)`, `insert_select`, `dynamic_insert_select`, `upsert`, `dynamic_upsert`, `do_nothing`, `returning` | [Writing rows](RELATIONAL_QUERIES.md#writing-rows) |
| Select output | `project`, `project<R>`, `into` | [Typed](PROJECTIONS.md) and [runtime](DYNAMIC_PROJECTIONS.md) projections |
| Identify a table occurrence | `source<T, Role>`, `tag<>`, `column` | [Sources](SOURCES.md) |
| Combine tables | `inner_join`, `left_join`, `relationship` | [Joins](JOINS.md) and [joined output](JOINED_QUERIES.md) |
| Load related records | `<refql/relationships.hpp>`, `include`, `to_one`, `to_many`, `through`, `through_keys`, `resolve_relationship` | [Relationship loading](RELATIONSHIP_LOADING.md) |
| Filter or count related records | `<refql/relationships.hpp>`, `where_has`, `where_missing`, `has`, `missing`, `related_count` | [Relationship predicates](RELATIONSHIP_PREDICATES.md) |
| Compute totals | `count`, `count_distinct`, `sum`, `avg`, `min`, `max`, `.filter(predicate)` | [Aggregates](AGGREGATES.md) |
| Group and filter results | `group_by`, `having`, `group_keys` | [Typed](GROUPING.md) and [runtime](DYNAMIC_GROUPING.md) groups |
| Reuse a SELECT | `prepare_select(db, query)`, then `execute(query)`, `execute_batch(query)` or `stream(query)` on the handle | [Prepared SELECTs](PREPARED_SELECT.md) |
| Read results | `execute(db, query)`, `stream(db, query)` | [Streaming](STREAMING.md) and [lifetimes](LIFETIMES.md) |
| Chunk PostgreSQL streams | `postgres::chunked{n}` as the final argument to `stream` or `for_each_view` | [Streaming options](STREAMING.md#postgresql-chunked-streaming) |
| Actively wait between PostgreSQL chunks | `postgres::chunked{n} \| postgres::active_wait{budget}` | [Wait budget](STREAMING.md#active-waiting-between-chunks) |
| Inspect rows without copying text and BLOBs | `for_each_view(db, query, callback)`, `plan->for_each_view(query, callback)`, `view_t<T>`, `own(row)` | [Borrowed views](BORROWED_VIEWS.md) |
| Read runtime selections in bulk | `execute_batch(db, query)`, `query.projection.locate(field)` | [Batches and reusable positions](DYNAMIC_PROJECTIONS.md#reusable-positions) |

Joined and grouped queries require explicit projections. Runtime field
resolution uses persisted names and checks scope. A left join makes fields
from the right side nullable. A failed operation carries a diagnostic even
when earlier streamed rows were valid.

## Native APIs and generated reference

For binding, raw queries, transactions, native handles and driver-specific
constraints see [SQLite](SQLITE.md), [SQLite codecs](CODECS.md) and
[PostgreSQL](POSTGRES.md). Use `./dev docs` for the common Doxygen reference,
`./dev sqlite docs` or `./dev postgres docs` to include one backend. Read
`build/docker/<common|sqlite|postgres>-gcc-16.2/tools/docs/docs/html/index.html`. Native builds
can enable `REFQL_BUILD_DOCS` and build `refql_docs`. Doxygen can omit or
misread experimental reflection syntax. Use the linked headers and compiled
examples to verify signatures.
