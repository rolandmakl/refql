# refql — Development roadmap

M0 through M19, M20a–M20k and M20.1 are complete. Prefer small increments that can be compiled, tested, and reviewed independently. Do not start a later milestone merely because it appears below.

## M0 — Reproducible C++26 environment

**Goal:** establish that the required experimental language features work before designing around them.

- Investigate a GCC 16-series release with static reflection support. Check the actual version, compiler documentation, flags (including `-freflection` if applicable), and standard library.
- Pin a verified Docker image or compiler installation and document how to build under Linux/WSL. Establish a minimal CMake configure/build/test workflow.
- Write minimal probes for reflection of a type and its members, member names, splicing, expansion statements, and reflection-visible annotations. Check constant-evaluation storage and supported annotation syntax. Record separate results for language and library features.
- Build a generic field visitor over an ordinary record; demonstrate heterogeneous member access and mutation where valid.
- Probe `std::expected` and any other standard-library features required by the next milestone; do not make modules or senders/receivers mandatory.

**Acceptance:** a fresh documented build compiles and runs the field-visitor test; feature support and any unsupported requirements are recorded with compiler version/flags. If annotations are unavailable, preserve the reflection requirement, report the limitation, and explicitly decide whether to defer annotation-dependent work. No ORM implementation is required yet.

## M1 — Native SQLite RAII layer

**Goal:** useful modern C++ SQLite access without reflection.

- Wrap connection and prepared statement ownership, open/close, prepare, step, reset, finalization and useful native error reporting.
- Implement primitive binding and row reading, including explicit NULL and text/blob lifetime policies.
- Provide explicit transaction handling with rollback on scope exit when uncommitted; document ownership, connection lifetime, and threading assumptions.

**Acceptance:** create a table with raw SQL, insert bound values, read rows, reuse a prepared statement, reopen a file-backed database, and verify rollback. Tests cover invalid SQL, constraint errors, invalid paths, resource moves and relevant lifetime behavior. No reflected types are needed.

## M2 — Generic value codecs

**Goal:** consistent C++ value conversion independent of entity reflection.

- Define a codec customization contract and constrain unsupported types with concepts where practical.
- Support integers, booleans, floating-point, strings, byte buffers, `std::optional<T>` and a documented chrono representation.
- Provide a custom codec example for an enum or strong domain type.

**Acceptance:** round-trip supported values through prepared statements; test NULL, empty text/blob, embedded NUL, integer boundaries, invalid conversions, and custom codec behavior. Distinguish a missing value from an empty/default value. Document supported representation and ownership.

## M3 — Reflected record binding and decoding

**Goal:** eliminate field-by-field serialization for simple records.

- Build a reusable member visitor and basic entity descriptor from verified C++26 reflection facilities.
- Compose codecs into record binding and row decoding. Support hand-written SQL with an explicit, validated mapping policy (named columns or documented positional projections).
- Start with accessible named fields and straightforward default-constructible records; diagnose unsupported cases.

**Acceptance:** one generic mapper round-trips at least two unrelated entity types without macros, handwritten member lists or per-entity serialization functions. A new supported member requires no mapper modification. Tests verify field order, NULL, type mismatches, missing columns, and result lifetime behavior.

## M4 — Annotation-driven schema generation

**Goal:** generate valid SQLite DDL from reflected relational metadata.

- Introduce the smallest annotation vocabulary needed for table/column names, primary keys, nullability, unique/index constraints, and transient fields. Use verified annotation facilities rather than assumed syntax.
- Separate logical metadata from physical SQLite type names and SQL spelling.
- Provide schema generation and explicit creation operations. Define generated-key behavior only to the extent required for current examples.

**Acceptance:** create a table directly from a reflected entity and verify the actual SQLite schema using introspection. Confirm constraints and indexes behave as documented. A transient member is omitted from schema and mapping. Invalid annotations and duplicate column names produce useful diagnostics. No automatic migration or destructive update.

## M4.1 — Reflected foreign keys and enforcement

**Goal:** declare single-column relationships through reflected members.

- Resolve table and column overrides, key eligibility and compatible C++ types at compile time.
- Generate quoted REFERENCES clauses and explicit actions. Enable and verify SQLite foreign keys on every connection.

**Acceptance:** verify the actual relationships, nullable references, enforcement, explicit referential actions and compile-time rejection of invalid targets. M8a.1 exposes relationships and M8a.2 adds join construction.

## M4.2 — Read-only schema inspection and validation

**Goal:** compare an entity with an existing SQLite table before using automatic CRUD.

- Compare columns, types, nullability, keys, unique constraints, indexes and foreign keys.
- Return a structured report for differences, separate from inspection failures. Define exact and compatible policies.

**Acceptance:** validate generated and hand-written tables, detect missing tables and mismatches, and preserve existing data. Applications own version tracking and migrations. M9 adds multi-table checks.

## M5 — Automatic CRUD (first application-ready milestone)

**Goal:** provide a complete persistence API that applications can use through public headers and CMake targets.

- Provide `refql` free functions that select compiled backend operations via ADL. Verify dispatch independently of SQLite.
- Generate explicit-column INSERT, SELECT, UPDATE and DELETE statements for single-table entities with one supported primary key.
- Implement bound values, clear not-found semantics, affected-row handling and explicit transaction composition. Return typed keys from insert and support opt-in generation for `std::int64_t`.
- Define a minimal consumable CMake target and a standalone example application, separate from the library internals.

**Acceptance:** create, insert, find, update, list and erase records; reopen the database to verify persistence. Demonstrate duplicate-key and missing-record behavior, safe binding of strings containing SQL syntax, and batch rollback. A standalone example builds and runs using only the public library interface.

## M6 — Query expressions and runtime composition

**Goal:** optional C++ expression-based SQL construction without imposing compile-time-only query structure or values.

### M6a — Typed expressions with runtime operands

- Represent reflected field references, comparisons, Boolean combinations, sorting and limits as structured expressions.
- Constrain field ownership and operand compatibility. Separate static expression structure from runtime operands; bind those operands in deterministic order using existing codecs.
- Define operand ownership, SQL NULL behavior, Boolean precedence and explicit execution. Keep raw SQL available. Start with runtime lowering if simpler; compile-time SQL generation is an optimization/learning opportunity.

**Acceptance:** queries with runtime integer/string values, compound expressions and ordering match hand-written SQL. Test changed runtime values with identical SQL shape, parameter order, NULL predicates, invalid field/type combinations (negative compile tests), and operand lifetime. No I/O during query construction.

### M6b — Dynamic queries and runtime field selection

- `dynamic_select<T>()` and typed queries converted with `.dynamic()` support conditional filters, runtime sorting and variable-length inputs. Both builders share the postfix description, select request, codecs and ADL dispatch.
- `dynamic_field<T>::resolve` validates exact persisted names. Comparisons reuse typed field constraints and report incompatible runtime selections through `result`.
- Repeated filters combine with AND. Explicit OR and NOT preserve grouping. Empty `IN` is false and consumes no parameters. SQLite checks the total parameter count including paging.

**Acceptance:** zero, one and several optional filters work with a stable builder type; runtime sort selection works without changing result type; unknown/transient field names, incompatible runtime values and malicious identifier-like input are rejected. Test ownership after original values go out of scope, deterministic binding, and results against hand-written SQL. Keep raw SQL available.

## M7 — Projections and lazy result sets

The three increments separate the shape of the result from how rows are retrieved.

### M7a — Typed projections and eager results

- Finish a static or dynamic query with `.project(field)`, `.project(first, second, ...)` or `.project<Record>()` for scalar, tuple or named records.
- Resolve persisted source indexes at compile time. Check ownership, uniqueness, exact names for named projections, member types and optionality.
- Pass the ordered selection through the existing ADL `execute_select` request. Decode only selected fields and return an owning vector.

**Acceptance** covers comparison with hand-written SQL, reordered and renamed members, repeated types, NULLs, decoding errors, unselected columns, negative compilation tests and dispatch to an independent backend.

### M7b — Runtime-selected projections

- Both builders accept resolved `dynamic_field<T>` arguments or a range. Construction rejects empty or duplicate selections. Resolution and type constraints reject transient and out-of-scope fields.
- `dynamic_row<T>` owns selected values in request order. Its variant indexes identify persisted fields and preserve optionality and repeated types. Checked typed and runtime access distinguish missing fields from SQL NULL.

**Acceptance** covers varying projection widths and types, stable field identity, requested order, invalid inputs, equivalent typed results and the distinction between an unselected column and SQL NULL.

### M7c — Lazy result sets

- `stream(db, query)` opens a move-only result set through ADL. SQLite reuses its prepared statement. Eager-only backends retain `execute`.
- Read owning rows through `next()` or iterate a single-pass C++20 input range of checked results. Exhaustion, failure and explicit `close()` release the cursor.
- The [C++23 generator probe](tests/cpp/generator.cpp) verifies lazy suspension and early exit. The public range shares the explicit cursor state.

**Acceptance** covers large result sets with bounded client-side row storage, equivalence with eager execution, errors during iteration, early termination, moved cursors, statement lifetime and invalidation. Document single-pass behavior and error propagation.

## M8 — Relationships, joins and grouping

M8 builds explicit multi-table reads and grouped results on the M6 query descriptions and M7 projection and cursor contracts. Relationship access performs no implicit I/O. Cascades remain explicit schema choices. M18 extends these joins to composite keys.

### M8a.1 — Relationship descriptors and qualified sources

- Reflect the source and target of an M4.1 foreign key. Preserve the target's persisted name, column index and referential actions.
- Identify each source by entity and role. Check membership and ambiguity in a compile-time query scope. Carry source and field indexes in predicates, ordering and projections.
- Run a qualified single-source query through the existing eager and lazy ADL operations.

**Acceptance** covers primary, unique and self-referencing targets, invalid roles and members, qualified static and dynamic queries, comparison with hand-written SQL, streaming and independent backends.

### M8a.2 — Foreign-key joins

- Use `refql::tag<>` for inline source roles. Retain named role types for reuse.
- Add explicit `inner_join` and `left_join` along annotated foreign keys in both directions. Support chains, self-joins and distinct roles for multiple references to the same table.
- Check every predicate, ordering and projection field against the joined scope. Require explicit scalar or tuple projections. Propagate outer-join nullability without nesting optionals.
- Pass ordered join terms through the existing eager and streaming ADL operations.

**Acceptance** covers matched and unmatched rows, one-to-many results, invalid endpoints, ambiguous fields, foreign-key enforcement and decoding errors. Compare typed results with explicit SQL and verify backend dispatch. See [foreign-key joins](docs/JOINS.md).

### M8a.3 — Joined projections and runtime composition

- Map joined fields to named result members with `project<R>(into<^^R::member>(column), ...)`. Check complete, unique assignments and exact types including outer-join nullability.
- Preserve the ordered join plan through `.dynamic()`. Support conditional filters, variable-length membership and runtime ordering.
- Resolve persisted names in the joined scope by token, runtime source index or unique name. Return owning dynamic rows that distinguish repeated roles and preserve optionality.
- Use the existing eager and streaming ADL requests and decode by output position. See [named and dynamic joined queries](docs/JOINED_QUERIES.md).

**Acceptance** covers repeated column names, alias-specific selections, missing or duplicate output assignments, out-of-scope runtime fields, ownership and streaming equivalence.

### M8b.1 — Aggregate expressions

- Support `count()`, `count(field)`, `min`, `max`, `sum` and `avg` in ungrouped scalar, tuple and explicitly mapped named projections.
- Validate operand types, source roles, exact output types and duplicate terms. Reject mixed bare fields and aggregates. Use signed 64-bit counts, optional widened sums, optional double averages and optional extrema.
- Preserve joins, filters, bound values and output paging on static and dynamic builders. Pass structured aggregate terms through eager and streaming ADL requests.

**Acceptance** covers empty and all-NULL inputs, row counts versus non-NULL counts on a left join, counts beyond 32 bits, malformed values, overflow and equivalent hand-written SQL. See [aggregate expressions](docs/AGGREGATES.md).

### M8b.2 — Typed grouping and HAVING

- Group typed or dynamic input by one or more distinct reflected fields. Require explicit scalar, tuple or named projections of keys and aggregates.
- Check every bare field in projections, HAVING predicates and ordering against the grouping keys. Validate ordering inherited from dynamic input before dispatch.
- Support aggregate comparisons, NULL tests, Boolean composition and ordering. Bind WHERE, HAVING, limit and offset in that order for both eager and streaming reads.

**Acceptance** covers NULL groups, empty input, multiple keys, invalid bare columns, aggregate filters, variable-length input lists, paging and equivalent hand-written SQL. See [typed grouping](docs/GROUPING.md).

### M8b.3 — Runtime grouping and combined queries

- Accept one or more resolved grouping keys on typed and dynamic inputs. Reject empty and duplicate selections. Check bare fields in projections, HAVING and ordering against the selected keys before dispatch.
- Use `project(refql::group_keys, ...)` to return an owning dynamic key row followed by typed aggregates. Preserve source roles, field identity, key order and effective optionality across eager and streaming reads.
- Combine joins with grouping, runtime predicates, aggregate filters and paging. Count a required child key to include parents with zero matching children.

**Acceptance** compares typed and runtime integer, text and nullable keys and grouped left joins against hand-written SQL. Tests cover invalid selections, repeated roles, empty input, operand order, cursor lifetime and conversion errors. See [runtime grouping](docs/DYNAMIC_GROUPING.md).

## M9 — Schema inspection and maintenance utilities

**Goal** — Give applications explicit tools to inspect and maintain databases. Applications own schema versions, migration sequencing, transformations and rebuild policy.

- Validate one or more reflected records with `validate_schema<Ts...>` through the existing per-table ADL contract. Collect drift in request order and propagate inspection failures.
- Offer deferred, immediate and exclusive SQLite transaction modes while preserving the no-argument deferred default.
- Check stored foreign-key relationships in SQLite's main database on explicit request. Keep the report independent of reflection and schema comparison.
- Demonstrate a versioned upgrade of durable data and a deliberate rebuild of a disposable cache in [application code](examples/maintenance/).

**Acceptance** covers multi-table drift, validation modes, backend dispatch, writer contention, orphan detection, NULL rowids, rollback and reopening a populated database. See [maintenance utilities](docs/MAINTENANCE.md).

## M10 — Optional PostgreSQL backend

**Goal** — Exercise the existing ADL contracts on a second engine while
preserving standalone SQLite builds and native driver capabilities.

| Increment | Completed work |
|---|---|
| M10a.1 | Independent CMake switches, optional libpq image and isolated PostgreSQL 17.12 integration server |
| M10a.2 | Connection, owning result buffer, checked borrowed rows and SQLSTATE diagnostics |
| M10a.3 | Owned binary parameters, named prepared statements and explicit transaction guards |
| M10b.1 | Checked scalar, byte, timestamp, nullable and custom codecs |
| M10b.2 | Shared reflected record visitation, binding and name-based decoding |
| M10c.1 | Quoted public tables, identity keys, constraints, indexes and DDL preview |
| M10c.2 | Foreign keys and catalog inspection through single-table and multi-table validation |
| M10d | Compiled CRUD overloads with returned keys and affected counts |
| M10e | Typed and dynamic predicates, ordering, limits and offsets |
| M10f | Typed and runtime projections, lazy single-row results and cleanup |
| M10g | Inner and left joins, aggregates, static and dynamic grouping, HAVING |
| M10h | Shared contracts, both drivers in one executable, independent builds and compatibility documentation |

**Acceptance met** — [Shared tests](tests/shared/) exercise both drivers
and [PostgreSQL-specific tests](tests/postgres/) cover resource lifetimes,
failure modes and native behavior. Native CMake defaults to SQLite.
The [Docker helper](docs/DEVELOPMENT.md) requires an explicit backend. See the
[compatibility and testing guide](docs/POSTGRES.md) and
[backend boundaries](docs/BACKENDS.md).

## M11 — Benchmarks, documentation and packaging

**Goal** — Make refql measurable and usable through verified examples,
reference documentation and an independently consumable package.

| Increment | Status and deliverable |
|---|---|
| M11a.1 | Complete. Optional Google Benchmark infrastructure and deterministic datasets |
| M11a.2 | Complete. Native, driver, mapping and high-level runtime measurements across both backends |
| M11a.3 | Complete. Query construction and process memory comparisons |
| M11a.4 | Complete. Clean and incremental consumer builds, compiler memory, object and executable sizes |
| M11a.5 | Complete. Reproducible commands, JSON data and reviewed [baseline reports](docs/BENCHMARKS.md) |
| M11b.1 | Complete. Short README, [getting started](docs/GETTING_STARTED.md), [development workflow](docs/DEVELOPMENT.md) and [query tour](docs/QUERY_TOUR.md) |
| M11b.2 | Complete. [Capabilities and type matrix](docs/FEATURES.md), [errors](docs/ERRORS.md) and [lifetimes](docs/LIFETIMES.md) |
| M11b.3 | Complete. [Executable examples](examples/README.md) with CTest coverage on SQLite, PostgreSQL and both in one program |
| M11b.4 | Complete. [Public API guide](docs/API.md), header comments and optional HTML reference |
| M11c.1 | Complete. Verified separate C++23 drivers and C++26 mapping libraries in static and shared builds |
| M11c.2 | Complete. [Installation rules and relocatable exports](cmake/install.cmake) |
| M11c.3 | Complete. [CMake component discovery](cmake/refqlConfig.cmake.in) with per-backend dependencies |
| M11c.4 | Complete. [CPack archives, backend and mapping options](docs/PACKAGING.md) |
| M11c.5 | Complete. Experimental 0.1.0 with exact version matching and the [MIT License](LICENSE) in all packages |
| M11d | Complete. [Independent consumer, component checks and relocation](tests/package/) |

**Acceptance for M11a and M11b** — Published results distinguish runtime,
compile time and peak resident memory. Reports state the environment,
transaction boundaries, statement reuse and limitations. The example
applications build and run from source.

**Acceptance for local packaging** — Move the installed prefix, then build
and run independent consumers using only installed targets. Exercise common
headers, each driver and reflected operations on enabled backends.

## M12 — Common refql additions

The [shared API](docs/RELATIONS.md) uses the existing ADL boundary for
common free functions. Native resources remain in the drivers.
Backend-specific extensions belong to separate milestones.

| Increment | Status and deliverable |
|---|---|
| M12a | Complete. Move-only savepoints, nesting, repeatable rollback, explicit acceptance and scope cleanup. [Bulk recovery](tests/shared/bulk.hpp) and [busy streams](tests/postgres/streaming.cpp). |
| M12b.1 | Complete. [Compile-time persisted names](tests/schema/names.cpp) for records, objects, reflected members and field tokens. |
| M12b.2 | Complete. Read-only `sql_view` mappings and logical `references` for joins on tables and views. |
| M12b.3 | Complete. Explicit `create_view` from parameter-free named projections. SQLite rejects definitions requiring direct-only aggregate checks. |
| M12c.1 | Complete. List and test for tables and views. Inspect columns, primary keys, indexes and foreign keys by mapped type or runtime name. |
| M12c.2 | Complete. Validate view kind and exposed columns. Support mixed schema reports with existing table validation. |

The [shared integration suite](tests/shared/relations.hpp) exercises
both engines, including a grouped employee count view, renamed and
reordered projection targets, a join back to a table, prepared reads,
borrowed results and externally created views. Applications continue
to own creation timing and migrations.

## M13 — Relational queries and writes

The [query guide](docs/RELATIONAL_QUERIES.md) and [shared tests](tests/shared/relational.hpp)
cover typed and dynamic builders on SQLite and PostgreSQL. All operations
use the existing ADL boundary and caller-controlled transactions.

| Increment | Status and deliverable |
|---|---|
| M13a | Complete. Compare in-scope fields of matching types, including qualified join sources. |
| M13b | Complete. Checked binary numeric expressions in projections and update assignments. |
| M13c | Complete. Inclusive `between`, `like` and literal prefix, suffix and substring matches. |
| M13d | Complete. Distinct rows and `count_distinct`, including runtime field selection. |
| M13e | Complete. `exists`, `first` and `one` with explicit empty and multiple-row outcomes. |
| M13f | Complete. Scalar IN subqueries, EXISTS and NOT EXISTS with optional equality correlation. |
| M13g | Complete. Explicit comparison joins alongside declared relationships for inner and left joins. |
| M13h | Complete. INSERT SELECT with checked source layout and typed or runtime destination fields. |
| M13i | Complete. Single-row upserts with supplied primary or unique keys and a skip-on-conflict option. |
| M13j | Complete. Eager RETURNING projections for inserts, upserts, updates and erases. |
| M13k | Complete. `union_all`, `union_distinct`, `intersect` and `except` with output layout validation. |

## M14 — Common table expressions and window functions

| Increment | Status and deliverable |
|---|---|
| M14a.1 | Complete. Read-only `cte<T, Role>` sources, aliases and scoped field resolution. |
| M14a.2 | Complete. Typed and dynamic definitions, named outputs and runtime layout checks. |
| M14a.3 | Complete. Dependent definitions, self joins, subqueries, set operations and INSERT SELECT. |
| M14a.4 | Complete. Recursive UNION ALL and UNION with checked seed and step records. |
| M14a.5 | Complete. Prepared compound reads, deterministic binding, streaming, borrowed callbacks and runtime batches. |
| M14b.1 | Complete. Typed and runtime partitions, ordering and checked source membership. |
| M14b.2 | Complete. Row numbering, ranking, distribution and buckets. |
| M14b.3 | Complete. Windowed counts, sums, averages and extrema with existing aggregate checks. |
| M14b.4 | Complete. Lag, lead, first, last and nth values with nullable results and checked offsets. |
| M14b.5 | Complete. Explicit ROWS frames with validated endpoints and bound distances. |
| M14b.6 | Complete. Combined ranking and filtering, dynamic projections, prepared shape checks and [benchmarks](docs/ANALYTICS.md#measurements). |

The [guide](docs/ANALYTICS.md) and [shared tests](tests/shared/analytics.hpp)
cover both SQL backends. Recursive steps use a single plain SELECT.
RANGE, GROUPS, EXCLUDE, materialization hints and engine-specific recursive
extensions remain deferred.

## M15 — Native SQLite backend expansion

Complete. [Native driver guide](docs/SQLITE_NATIVE.md) and
[driver tests](tests/sqlite/). The existing connection defaults, common
ADL requests and PostgreSQL API are unchanged. New driver facilities
use C++20 and the shared [result contract](docs/ERRORS.md).

| Step | Delivered |
|---|---|
| M15a | Explicit access modes, URI option, busy timeout, capabilities and connection counters |
| M15b | Checked PRAGMAs, WAL autocheckpoint and checkpoint reports |
| M15c | Integrity reports, optimize, analyze, vacuum and vacuum into a file |
| M15d | Incremental online backup and restore between connections with exclusive destination access |
| M15e | Fixed-size incremental BLOB I/O with checked offsets and a [typed field overload](tests/query/sqlite_native.cpp) |
| M15f | Scoped progress callbacks and cooperative cancellation using stop tokens |
| M15g | Statement counters and EXPLAIN QUERY PLAN for SQL, typed and dynamic reads |
| M15h | Scalar, aggregate and window functions with owned callbacks and per-group state |
| M15i | Nonthrowing UTF-8 collations |
| M15j | Scoped update, commit, rollback and statement trace hooks |
| M15k | Bound ATTACH and DETACH, database listing |
| M15l | Optional owned serialization and copying deserialization into a fresh memory database |
| M15m | Optional FTS5 creation and ranked searches |
| M15n | Optional JSON validation, conversion, extraction and JSONB |
| M15o | Explicit trusted native extension loading and owned SQLite module registration |

## M16 — Native PostgreSQL backend expansion

Complete. The [native guide](docs/POSTGRES_NATIVE.md) covers
the opt-in driver operations. Existing connection strings, plain `BEGIN`,
blocking execution and common ADL requests retain their defaults.

| Step | Delivered |
|---|---|
| M16a | Structured connection options, connection metadata and transaction status |
| M16b | Transaction isolation, read access and optional deferrability |
| M16c | Typed session and transaction-local timeouts and application name |
| M16d | Owning server diagnostics, SQLSTATE predicates and scoped notice handling |
| M16e | One-shot cancellation handles and stop-token execution |
| M16f | Scoped LISTEN, polling, timed waits and bound NOTIFY payloads |
| M16g | EXPLAIN and explicit EXPLAIN ANALYZE for raw, typed and dynamic queries, text and JSON plans |
| M16h | Checked UUID, JSON, JSONB, date, time, timestamp, interval, exact numeric and one-dimensional array codecs |
| M16i | Connection-scoped schema qualification for generated statements, validation and catalog inspection |
| M16j | Bound function and procedure calls, scalar and reflected row decoding |
| M16k | Streaming text, CSV and binary COPY in both directions |
| M16l | Session and transaction advisory locks, shared and exclusive, blocking and try calls |
| M16m | Transaction-bound RAII large objects with 64-bit positioning and truncation |
| M16n | Materialized views from SQL, typed and dynamic reads, inspection and explicit refresh |
| M16o | Relation-specific VACUUM, ANALYZE and REINDEX |
| M16p | Extension discovery and explicit create, update and drop operations |
| M16q | Windowed pipelines of parameterized commands with ordered results and indexed errors |

## M17 — C++20 native drivers and C++26 reflected mapping

Complete. Both native drivers build and run under C++20. The default
build retains C++26 reflection, the mapped APIs and ADL dispatch. See
[standalone builds](docs/PACKAGING.md#standalone-c20-builds) and the
[portable error model](docs/ERRORS.md).

| Step | Status |
|---|---|
| M17a | Complete. C++20 probes and C++23 driver benchmark baseline |
| M17b | Complete. Portable expected, unexpected, void and checked access |
| M17c | Complete. Drivers, callbacks, mapping, examples and tests use the shared result type |
| M17d | Complete. C++20 SQL rendering, range searches and recursive CTE traversal |
| M17e | Complete. SQLite driver, codecs and native tests in C++20 |
| M17f | Complete. PostgreSQL driver, binary wire conversions, COPY and native tests in C++20 |
| M17g | Complete. Standalone driver builds, CMake exports and relocatable packages |
| M17h | Complete. [Mixed-standard callbacks and results](tests/cpp/mixed.cpp), C++20 consumers and mapped integration tests |
| M17i | Complete. [Runtime comparison](docs/BENCHMARKS.md#m17-driver-comparison) against the C++23 baseline |

## M18 — Composite keys and relationships

Complete on SQLite and PostgreSQL. [Composite keys and relationships](docs/COMPOSITE_KEYS.md)
use the existing ADL operations and caller-owned transactions. A unique
pair permits either component to repeat. Single-column keys keep their
scalar type and generated IDs remain opt-in.

| Step | Implemented scope |
|---|---|
| M18a | Ordered column groups in reflected metadata and C++20 requests. Composite UNIQUE creation, inspection and validation on both backends. |
| M18b | Typed and dynamic upsert targets for a complete declared unique group. Test partial targets, NULLs, skipped rows and RETURNING. |
| M18c | Supplied composite primary keys, schema checks and typed key values. Preserve scalar `key_type_t<T>` for single-column keys. |
| M18d | Single-row and prepared CRUD. Bind every key component in declared order and exclude the entire key from update assignments. |
| M18e | Bulk CRUD, ordered lookups with duplicates and misses, parameter limits and deterministic keyset pagination. |
| M18f | Multi-condition ON clauses, composite foreign keys, referential actions and relationship joins with typed and runtime field selection. |
| M18.1 | Correct PostgreSQL NULL ordering after multi-condition joins. Both backends test typed and dynamic chains with ascending and descending sorts. |

See the [shared integration suite](tests/shared/composite.hpp),
[invalid declarations](tests/schema/invalid.cpp) and
[ordered lookup benchmarks](docs/BENCHMARKS.md#m18-composite-lookups).

## M19 — Connection factories and synchronous pooling

The [C++20 factory contract](docs/CONNECTION_FACTORIES.md) lets a caller
open independent sessions while existing synchronous code keeps its own
connection. [D094](docs/DECISIONS.md#d094--separate-opening-configuration-from-session-ownership)
records the ownership and credential choices.

| Increment | Scope |
|---|---|
| M19a | Complete. [Factory concept and type deduction](include/refql/connection_factory.hpp), owning SQLite and PostgreSQL factories, custom callables and concurrent opens. |
| M19b | Complete. Extract an owning factory or open a fresh session. Require file-backed SQLite storage and explicit PostgreSQL configuration retention. |
| M19c | Complete. ADL session inspection and local reuse checks. Cover [SQLite](tests/sqlite/factory.cpp) and [PostgreSQL](tests/postgres/factory.cpp) reservations, transactions, callbacks and outstanding resources. |
| M19d | Complete. [Move-only leases](docs/CONNECTION_POOLS.md#lease-ownership) provide exclusive access and return idle sessions on destruction. |
| M19e | Complete. [Bounded synchronous pools](include/refql/connection_pool.hpp) open initial sessions and reserve capacity before growing on demand. [SQLite](tests/sqlite/pool.cpp) and [PostgreSQL](tests/postgres/pool.cpp) integration tests. |
| M19f | Complete. [Immediate, blocking, timed and cancellable acquisition](docs/CONNECTION_POOLS.md#waiting-for-capacity). [C++20 tests](tests/cpp/connection_pool.cpp) cover concurrent opens, failure recovery and waking waiters. |
| M19g | Complete. [Checkout policies](docs/CONNECTION_POOLS.md#checkout-policies) for backend reset, validation probes, discard and one bounded replacement. Defaults retain local checks and on-demand opening. |
| M19h | Complete. [Retired sessions](docs/CONNECTION_POOLS.md#retirement-and-capacity) count toward capacity until their last owning dependent releases the session. |
| M19i | Complete. [Thread ownership](docs/CONNECTION_POOLS.md#threads) with [SQLite affinity checks](tests/sqlite/pool.cpp) and [concurrent PostgreSQL acquisition](tests/postgres/pool.cpp). |
| M19j | Complete. [Scoped helpers](docs/CONNECTION_POOLS.md#scoped-work) preserve concrete connection types, results and transaction guards. [Shared tests](tests/shared/pool.hpp) include failed commits. |
| M19k | Complete. [Synchronized statistics and shutdown](docs/CONNECTION_POOLS.md#statistics-and-shutdown) wake blocked callers and preserve outstanding leases. |
| M19l | Complete. [Concurrency tests](tests/cpp/connection_pool.cpp), [benchmarks](docs/BENCHMARKS.md#m19-synchronous-pools), [relocated package checks](tests/package/consumer/) and documentation. |

## M20 — Optional asynchronous execution

The [C++20 worker pool](docs/ASYNC.md) owns independent blocking sessions.
Existing synchronous callers keep their connections and execution model.
See [D098](docs/DECISIONS.md#d098--worker-owned-asynchronous-execution) and [D099](docs/DECISIONS.md#d099--async-operations-and-cooperative-stop).

| Increment | Scope |
|---|---|
| M20a | Complete. Fixed `std::jthread` workers, bounded FIFO queue, stop-aware waits and [concurrent submission tests](tests/cpp/async_pool.cpp). |
| M20b | Complete. Open one session per worker using M19 factories, propagate startup failures and confine cleanup to the worker. [SQLite](tests/sqlite/async.cpp) and [PostgreSQL](tests/postgres/async.cpp) integration tests. |
| M20c | Complete. [Future-based submission](include/refql/async.hpp), move-only callables and results, diagnostics, exception propagation and [installed consumer checks](tests/package/consumer/). |
| M20d | Complete. Callable scheduling, move-only [operations](include/refql/async/operation.hpp), [mapped CRUD, bulk and typed/dynamic queries](include/refql/async/mapping.hpp), and single-session transaction jobs. |
| M20e | Complete. Stop tokens, deadlines, waiting or rejecting on saturation, drain and cancellation policies. Tested with native SQLite and PostgreSQL interruption. |
| M20f | Complete. C++20 coroutine tasks, awaitable operations, [concurrency and lifetime tests](tests/cpp/async_operation.cpp), [mapped integration](tests/query/async_mapping.cpp) and [benchmarks](docs/BENCHMARKS.md#m20-asynchronous-execution). |
| M20g | Complete. [Transaction jobs](docs/ASYNC.md#mapped-work-and-transactions) and worker affinity for reusable statements. Ordinary submissions remain independent. |
| M20h | Complete. [Completion callbacks and custom executors](docs/ASYNC.md#completion-callbacks) with single delivery and exception propagation. |
| M20i | Complete in M20f. [C++20 tasks and awaitable operations](docs/ASYNC.md#coroutines) also support callback completion and stream reads. |
| M20j | Complete. [Prepared operations](docs/ASYNC.md#prepared-operations), typed and dynamic mapped queries, and [bounded streaming](docs/ASYNC.md#bounded-streams) with cooperative shutdown. |
| M20k | Complete. [Delivery, affinity and lifetime tests](tests/cpp/async_delivery.cpp), [native scheduling](benchmarks/async.cpp) and [mapped streaming benchmarks](benchmarks/async_stream.cpp) for both drivers. |
| M20.1 | Complete. Preserve eager coroutine startup and coordinate frame cleanup across threads. [Lifetime and race tests](tests/cpp/async_task.cpp) cover both cleanup orders, moves, early drops and nested resumption under sanitizers. See [D114](docs/DECISIONS.md#d114--eager-task-frame-lifetime). |

See [D100](docs/DECISIONS.md#d100--completion-affinity-and-bounded-delivery) for lifetime and shutdown decisions.

## M21 — Optimistic concurrency control

Deferred. Consider opt-in revision checks for updates and deletes on
SQLite and PostgreSQL. Direct updates would take the expected revision
from the entity. Typed and dynamic queries could supply it explicitly
without loading the full entity. Successful updates would increment the
revision atomically. Applications would decide how to resolve conflicts.

## M22 — Observability, tracing and runtime statistics

Deferred. Consider opt-in query tracing, execution timings, slow-query
callbacks and statement execution and failure counts for both backends.
For async pools, track queue depth, wait times and worker utilization.
Measure the overhead with instrumentation enabled and disabled.

## M23 — Relationship loading

Complete. [Usage guide](docs/RELATIONSHIP_LOADING.md), [design decision](docs/DECISIONS.md#d102--explicit-batched-relationship-loading)
and [shared integration tests](tests/query/relationships.cpp). M21 and M22 remain deferred.

| Step | Delivered |
|---|---|
| M23a | Direct `to_one` and `to_many` paths over foreign keys and logical references. |
| M23b | Inferred `through<^^Junction>` and directed two-member junctions. |
| M23c | Ordered composite endpoints via `through_keys` and explicit directions for self relationships. |
| M23d | Typed and dynamic `include` on root records and projections. |
| M23e | Checked runtime endpoint and junction selection by persisted names. |
| M23f | Owning tuples, optional single targets, empty collections and cardinality diagnostics. |
| M23g | Positional named aggregate projections. |
| M23h | Explicit `into`, `root` and zero-based `included<I>` mappings. |
| M23i | Flattened fields, hidden association keys and projected junction payloads. |
| M23j | Recursive caller-owned PMR result storage and `refql::pmr::result_t`. |
| M23k | Bounded position-based batches and common ADL dispatch. |
| M23l | SQLite execution with the connection's variable limit. |
| M23m | PostgreSQL execution with typed parameter casts. |
| M23n | Multiple sibling and nested includes with independent collection assembly. |
| M23o | Child predicates, ordering, per-parent offset and limit. |
| M23p | Reusable prepared handles and runtime shape checks. |
| M23q | Worker-affine async execution, prepared jobs and cooperative cancellation. |
| M23r | Owning streams with bounded root pages and independent async delivery capacity. |
| M23s | [Benchmarks](docs/BENCHMARKS.md#m23-relationship-loading) comparing joins, repeated lookups, direct and junction loading, preparation and PMR. |

## M24 — Relationship predicates

Complete. [Usage guide](docs/RELATIONSHIP_PREDICATES.md), [design decision](docs/DECISIONS.md#d103--correlated-relationship-predicates)
and [shared integration tests](tests/query/relationship_predicates.cpp).
Filtering and counting reuse M23 paths without scheduling child reads.

| Step | Delivered |
|---|---|
| M24a | Engine-independent descriptions for correlation keys, scoped joins, filters and parameter counts. |
| M24b | Typed `where_has`, `where_missing`, `has` and `missing`. |
| M24c | Filtered paths and Boolean composition with ordinary predicates. |
| M24d | Dynamic builders and checked runtime endpoint and field resolution. |
| M24e | Composite keys, junctions, self references and nested paths. |
| M24f | All six integer comparisons on `related_count` and checked thresholds. |
| M24g | SQLite validation, scoped aliases and bound correlated subqueries. |
| M24h | PostgreSQL validation and rendering with numbered parameters through the existing ADL boundary. |
| M24i | Scalar, tuple and named count projections. |
| M24j | Runtime field projections with typed counts and count ordering. |
| M24k | Recursive prepared shape checks with value rebinding. |
| M24l | Includes, PMR, borrowed reads, streams and async execution. |
| M24m | Filtered updates and erases with prepared execution and `RETURNING`. |
| M24n | Compile-time rejection, runtime validation and SQL reference checks on both backends. |
| M24o | [Benchmarks](docs/BENCHMARKS.md#m24-relationship-predicates) for selectivity, junctions, grouping and pre-aggregation. |

## M25 — Composable SQL expressions

M25a–M25v implement [nested arithmetic](docs/RELATIONAL_QUERIES.md#nested-arithmetic)
and [scalar expressions](docs/RELATIONAL_QUERIES.md#scalar-expressions) on both backends.
[Computed grouping](docs/GROUPING.md#computed-keys-and-having),
[filtered aggregates](docs/AGGREGATES.md#computed-inputs-and-filters)
and [window inputs](docs/ANALYTICS.md#computed-window-inputs) share the same
expressions. See [D106](docs/DECISIONS.md#d106--computed-keys-and-aggregate-inputs)
and the [shared tests](tests/query/reductions.cpp).
See [D104](docs/DECISIONS.md#d104--composable-numeric-projections) and
[D105](docs/DECISIONS.md#d105--scalar-expressions-in-select-queries) for the design.
The [arithmetic](tests/query/arithmetic.cpp) and [scalar](tests/query/scalar.cpp)
tests exercise both engines alongside the [C++20 renderer tests](tests/query/sql_builder.cpp).
[Computed writes](docs/RELATIONAL_QUERIES.md#computed-writes), relationship counts
and subquery correlations use the same expression descriptions. See
[D107](docs/DECISIONS.md#d107--expressions-in-writes-and-correlations)
and the [shared integration tests](tests/query/expression_writes.cpp).
The [execution guide](docs/RELATIONAL_QUERIES.md#running-computed-queries)
covers result ownership and plan reuse. [D108](docs/DECISIONS.md#d108--running-computed-queries)
records how the same queries run on a worker.

| Step | Scope | Status |
|---|---|---|
| M25a | Common postfix value descriptions and numeric domains | Complete |
| M25b | Typed trees with owned operands, source checks and propagated nullability | Complete |
| M25c | Nested arithmetic, symmetric operands, unary minus and integral remainder | Complete |
| M25d | Dynamic expressions, typed `resolve_as<T>` and checked runtime result selection | Complete |
| M25e | SQLite rendering with checked intermediate values and divisors | Complete |
| M25f | PostgreSQL type handling and linear SQL growth | Complete |
| M25g | `coalesce` and `nullif` with inferred result nullability | Complete |
| M25h | Searched CASE with multiple branches and optional fallback | Complete |
| M25i | Explicit numeric casts with checked ranges | Complete |
| M25j | Text case, trimming, length, concatenation, substring and replacement | Complete |
| M25k | Absolute value, rounding, floor and ceiling | Complete |
| M25l | Computed WHERE predicates, projections and ordering on both SELECT builders | Complete |
| M25m | Computed GROUP BY keys, HAVING predicates and ordering with shared key bindings | Complete |
| M25n | Computed aggregate inputs and per-aggregate FILTER predicates | Complete |
| M25o | Computed navigation and aggregate window inputs, partition and ordering expressions | Complete |
| M25p | Computed UPDATE assignments and row-local RETURNING projections for writes | Complete |
| M25q | Composable relationship counts, computed child clauses and subquery correlations | Complete |
| M25r | Prepared expression shapes across clauses, including INSERT, upsert and INSERT SELECT commands | Complete |
| M25s | [Eager, prepared, streamed, borrowed, PMR, batch and async execution](tests/query/expression_modes.cpp), including async command preparation | Complete |
| M25t | SQL reference results and arithmetic error recovery on both engines, plus [C++20 ADL checks](tests/query/range.cpp) | Complete |
| M25u | [Benchmarks](docs/BENCHMARKS.md#m25-composable-expressions) for 32 and 100,000 inputs, handwritten SQL and C++ controls | Complete |
| M25v | [Executable example](examples/expressions/main.cpp) and [execution guide](docs/RELATIONAL_QUERIES.md#running-computed-queries) | Complete |

## M26 — Conditional and expression-based upserts

[Conditional upserts](docs/RELATIONAL_QUERIES.md#conditional-upserts) use a
single statement. New rows insert normally. Conflicts can update selected
columns from the stored and proposed rows, subject to a predicate.

| Step | Scope | Status |
|---|---|---|
| M26a | Scope `excluded(field)` to conflict actions and resolve proposed columns by persisted name. | Complete |
| M26b | Typed and dynamic SET and WHERE, automatic assignments when SET is omitted, key and nullability checks. | Complete |
| M26c | [C++20 ADL dispatch](tests/query/range.cpp) and shared SQLite and PostgreSQL rendering with checked arithmetic. | Complete |
| M26d | Prepared action shape checks, RETURNING, PMR storage and [async execution](tests/query/expression_modes.cpp). | Complete |
| M26e | [Shared tests](tests/query/upsert.cpp), invalid programs, composite targets, skipped updates and rollback recovery. | Complete |

## M27 — SQL expression trees and parsing

Both drivers parse and inspect SQL scalar expressions in C++20. Runtime
and compile-time storage share one immutable view over postorder nodes.
The C++26 reflection bridge is independent of M25 execution.
See the [guide](docs/AST.md), [design](docs/DECISIONS.md#d113--comparing-schema-expressions),
[parser tests](tests/sql/ast.cpp), [catalog tests](tests/sql/backend.cpp)
and [measurements](docs/BENCHMARKS.md#m27-sql-expression-trees).

| Step | Scope | Status |
|---|---|---|
| M27a | Node vocabulary, indexed tree, fixed-size storage and shared view. | Complete |
| M27b | Construction invariants and constexpr traversal. | Complete |
| M27c | Lexer, source ranges, limits and diagnostics. | Complete |
| M27d | Pratt parser, arithmetic and precedence. | Complete |
| M27e | Comparisons, Boolean logic, NULL tests, BETWEEN and IN. | Complete |
| M27f | Functions, casts, CASE and literal forms. | Complete |
| M27g | SQLite-specific syntax and schema expression extraction. | Complete |
| M27h | PostgreSQL-specific syntax and catalog expressions. | Complete |
| M27i | Resolve names, check types and collect dependencies. | Complete |
| M27j | Structural equality. | Complete |
| M27k | Normalization and comparison policies. | Complete |
| M27l | Difference reports and formatting. | Complete |
| M27m | Convert reflected M25 expressions into schema metadata. | Complete |
| M27n | Backend rendering and round-trip tests. | Complete |
| M27o | Resource limits, malformed inputs and randomized parser testing. | Complete |
| M27p | Benchmarks, documentation and packaging verification. | Complete |

## M28 — AST-based query renderers

SQLite and PostgreSQL use the [generated statement trees](docs/AST.md#generated-statements)
directly. The typed builders link fixed scalar and predicate trees at
compile time. Dynamic builders own contiguous node ranges with optional
caller-provided memory resources. Both expose the same views through
ADL to C++20 drivers. Reflected table symbols, operand binders and result
decoders keep their own lifetimes. SQL generation never reconstructs
a tree from postfix instructions.

M27 keeps the separate spelling and source locations needed for schema
inspection. See [D115](docs/DECISIONS.md#d115--generated-statement-trees)
for representation choices and [driver changes](docs/BACKENDS.md#statement-trees-and-binary-compatibility)
for rebuild and source compatibility requirements. The M28e measurement
was moved to M28j so the comparison exercises complex statements as well
as individual expressions.

| Step | Scope | Status |
|---|---|---|
| M28a | Inventory renderer inputs and capture the [SQLite and PostgreSQL baseline](docs/benchmarks/m28a.md) for CPU, allocations, working sets, simulated caches and build costs. | Complete |
| M28b | Define compact semantic nodes, statement roots, symbol and parameter references, ownership and bounded traversal. Measure layouts before committing to one. | Complete |
| M28c | Build typed and dynamic scalar trees directly. Verify static storage and runtime operand ownership. | Complete |
| M28d | Render the same scalar projection on both drivers through ADL. Preserve checked arithmetic, quoting, binding order and diagnostics. | Complete |
| M28e | Compare correctness, CPU, allocations, footprint, cache behavior, build costs and code complexity. Measure alongside M28j after complex query coverage. | Complete |
| M28f | Move SELECT, joins, predicates, projections, ordering and keyset pagination to statement trees. | Complete |
| M28g | Cover grouping, aggregates, windows, relationships, correlated subqueries, set operations and CTEs. | Complete |
| M28h | Cover CRUD, bulk shapes, mutations, upserts, RETURNING and generated SQL for views and schema objects. | Complete |
| M28i | Verify prepared reuse, streaming, async, PMR and non-SQL ADL consumers. Remove legacy renderer inputs and temporary conversion paths. | Complete |
| M28j | Run the full comparison on both backends, publish results and document the final renderer contract. | Complete |

## M29 — Database defaults, partial inserts and generated columns

[Database defaults and generated columns](docs/DEFAULTS.md) use the
schema AST and the existing write operations. Omission is explicit.
The database owns computation, callers own transactions and migrations.
See [D117](docs/DECISIONS.md#d117--omission-database-defaults-and-generated-columns)
and the [equivalent SQL measurements](docs/benchmarks/m29.md).

| Step | Scope | Status |
| --- | --- | --- |
| M29a | Distinguish ordinary, defaulted, identity and computed fields in the write policy. | Complete |
| M29b | Reflect literal and clock defaults and generation formulas. | Complete |
| M29c | Check table scope, dependencies, types, nullability and conflicting annotations. | Complete |
| M29d | Attach sparse expression trees to CREATE TABLE and resolve them before execution. | Complete |
| M29e | SQLite stored and virtual columns, native arithmetic and epoch seconds. | Complete |
| M29f | PostgreSQL 17 stored columns, text and whole-second clock defaults. | Complete |
| M29g | Inspect formulas and storage and compare catalog expressions. | Complete |
| M29h | Report missing, unexpected, changed and indeterminate definitions in both validation modes. | Complete |
| M29i | Skip computed members in CRUD and prohibit explicit assignment. | Complete |
| M29j | Typed partial INSERT with required-field checks and DEFAULT VALUES. | Complete |
| M29k | Dynamic insert targets, resolved fields and persistent errors. | Complete |
| M29l | Omit defaulted or nullable fields from an owned record command. | Complete |
| M29m | Preserve UPSERT, INSERT SELECT and RETURNING semantics. | Complete |
| M29n | Align grouped widths, key order, pipelines, rowid keys and COPY. | Complete |
| M29o | Exercise prepared plans, PMR, asynchronous execution and a non-SQL ADL consumer. | Complete |
| M29p | Compile failures, schema round trips, drift and transaction tests. | Complete |
| M29q | Compare partial inserts and computed RETURNING with equivalent parameterized SQL, including C++ allocations. | Complete |
| M29r | Document usage, backend limits and decisions and check relocated packages. | Complete |

## M30 — CHECK constraints, partial indexes and expression indexes

[Usage and limitations](docs/CONSTRAINTS.md) · [SQL comparison and plans](docs/benchmarks/m30.md)

| Step | Scope | Status |
|---|---|---|
| M30a | Probe constant evaluation of field, scalar and predicate builders. | Complete |
| M30b | Discover `schema_of(std::type_identity<T>)` by ADL after the entity is complete. | Complete |
| M30c | Carry CHECKs, ordered keys and optional predicates in the CREATE TABLE AST. | Complete |
| M30d | Check row scope, Boolean predicates, duplicate names and repeated terms. | Complete |
| M30e | Render named CHECKs using native row expressions. | Complete |
| M30f | Compose simple and mixed-direction index keys. | Complete |
| M30g | Support partial predicates and unique indexes independently and together. | Complete |
| M30h | Support computed keys and mixed column and expression indexes. | Complete |
| M30i | Generate SQLite and PostgreSQL DDL through backend resolution. | Complete |
| M30j | Keep index definitions separate from relationship and conflict-target keys. | Complete |
| M30k | Reuse captureless `schema_expr` factories in typed, dynamic, prepared and PMR queries. | Complete |
| M30l | Extract SQLite CHECKs, partial predicates and expression keys from the catalog. | Complete |
| M30m | Inspect PostgreSQL catalog expressions, index options and validation status. | Complete |
| M30n | Compare named definitions in exact and compatible validation modes. | Complete |
| M30o | Cover compile failures, enforcement, transaction recovery, drift and NULLs. | Complete |
| M30p | Compare prepared SQL and query builders, plans, index sizes and write costs. | Complete |
| M30q | Publish the guide, record the decision and verify relocated packages. | Complete |

## M31 — Date, time and duration expressions

[Temporal guide](docs/TEMPORAL.md) · [SQL comparison](docs/benchmarks/m31.md)

| Step | Scope | Status |
|---|---|---|
| M31a | Define UTC instants, civil dates, times of day and fixed tick units. | Complete |
| M31b | Add SQLite integer codecs through microseconds and retain whole Unix seconds. | Complete |
| M31c | Reuse PostgreSQL native date, time and timestamp codecs and add fixed durations. | Complete |
| M31d | Share temporal AST domains and validate result types in C++20. | Complete |
| M31e | Type timestamp and duration arithmetic and propagate NULLs. | Complete |
| M31f | Support dynamic field selection, checked arithmetic and result resolution. | Complete |
| M31g | Extract calendar and clock components including ISO weekdays. | Complete |
| M31h | Floor, truncate, convert precision and expose `duration_count<Unit>`. | Complete |
| M31i | Implement calendar boundaries and clamped month and year shifts. | Complete |
| M31j | Provide a statement clock independent of schema clock defaults. | Complete |
| M31k | Evaluate checked integer and calendar operations on SQLite. | Complete |
| M31l | Render PostgreSQL operations with explicit UTC rules. | Complete |
| M31m | Support temporal groups, aggregates and windows. | Complete |
| M31n | Exercise updates, RETURNING and relationship predicates. | Complete |
| M31o | Verify prepared rebinding, streaming, borrowed views, async and PMR. | Complete |
| M31p | Support native whole-second date and month/year boundaries in schema expressions. | Complete |
| M31q | Test unsupported combinations, precision errors, leap dates, pre-epoch values and overflow. | Complete |
| M31r | Compare with equivalent prepared SQL, document semantics and verify relocated packages. | Complete |

## M32 — Exact decimals and monetary values

[Decimal guide](docs/DECIMALS.md) · [SQL comparison](docs/benchmarks/m32.md)

| Step | Scope | Status |
|---|---|---|
| M32a | C++20 fixed-point values with signed 64-bit coefficients and scales 0–18. | Complete |
| M32b | Application-defined currency tags and checked unit compatibility. | Complete |
| M32c | Exact text parsing, fixed-scale formatting and constexpr factories. | Complete |
| M32d | Wide arithmetic, overflow checks and six explicit rounding modes. | Complete |
| M32e | Integer codecs, optional values and PMR results on both backends. | Complete |
| M32f | Compact AST scale domains, rounding metadata and operation validation. | Complete |
| M32g | Typed operators, comparisons, rescaling, multiplication and division. | Complete |
| M32h | Dynamic fields, erased currency checks and runtime result scales. | Complete |
| M32i | SQLite checked scalar callbacks and wide sums with window inverses. | Complete |
| M32j | PostgreSQL BIGINT storage and exact NUMERIC intermediates. | Complete |
| M32k | Exact sums, averages, extrema, FILTER, grouping and HAVING. | Complete |
| M32l | CTEs, running totals and sliding window averages. | Complete |
| M32m | Mutations, RETURNING, upserts and relationship predicates. | Complete |
| M32n | Defaults, checks, indexes, generated columns and native overflow guards. | Complete |
| M32o | Prepared shape checks, streaming, borrowed views and async jobs. | Complete |
| M32p | Boundary cases, rational reference tests and SQL differential tests. | Complete |
| M32q | Prepared SQL comparisons on 100,000 invoices and storage sizes. | Complete |
| M32r | Usage guide, design rationale and package relocation tests. | Complete |

## M33 — JSON storage, extraction and manipulation

[Usage guide](docs/JSON.md) · [D122](docs/DECISIONS.md#d122--json-storage-and-typed-paths) · [SQL comparison](docs/benchmarks/m33.md)

| Step | Scope | Status |
|---|---|---|
| M33a | Owning JSON and JSONB values with a UTF-8 interface in C++20. | Complete |
| M33b | Caller-owned PMR documents and borrowed row views. | Complete |
| M33c | Reflected document storage and optional fields. | Complete |
| M33d | SQLite TEXT and native JSONB BLOB storage, capability and validity checks. | Complete |
| M33e | PostgreSQL native JSON and versioned JSONB codecs. | Complete |
| M33f | Owned paths with separate keys and array indexes. | Complete |
| M33g | Scalar AST domains, argument validation and bound paths. | Complete |
| M33h | Strict nullable scalar extraction and subtree selection. | Complete |
| M33i | Kind, existence, JSON null and array length. | Complete |
| M33j | Explicit representation changes and JSON null operands. | Complete |
| M33k | Set, insert, replace and remove operations. | Complete |
| M33l | Append and positional array insertion. | Complete |
| M33m | Typed and resolved fields, runtime domain checks and projections. | Complete |
| M33n | Predicates, relationships, CTEs, aggregates and windows. | Complete |
| M33o | Record writes, INSERT SELECT, updates, upserts and RETURNING. | Complete |
| M33p | Fixed-path CHECKs, generated columns, expression indexes and validation. | Complete |
| M33q | Prepared queries, streams, async jobs and lifetime tests. | Complete |
| M33r | Malformed documents, invalid paths, wrong kinds and NULL tests. | Complete |
| M33s | Prepared SQL controls and column sizes on 100,000 documents. | Complete |
| M33t | User guide, backend matrix and design decision. | Complete |

Native containment, GIN configuration, table-valued expansion, JSON
aggregation and JSON5 remain outside the portable API.

## M34 — Full-text search

Planned. Explore search, ranking and indexing while keeping backend-specific tokenizer and query options explicit.

## M35 — Advanced window frames and ordered set operations

Planned. Extend window framing and investigate ordering and paging the final result of a set operation.

## C13 — Optional storage

Deferred. Retain `std::optional` for nullable values, lookup results and
stream exhaustion. Revisit storage if large, sparse ordered bulk lookups
show significant memory pressure. Compare the current representation
with an opt-in dense vector of matches and an input-position map.

## C14 — Results and exceptions

Compare plain returns with exceptions, the original inline
[result contract](docs/ERRORS.md) and a result with smaller error storage.
Measure actual binding, decoding, CRUD and streaming on both backends,
including successful calls, rare failures and repeated failures. Compare
latency, allocation counts, binary size and propagation through callbacks.
Keep misses, SQL NULL and exhaustion distinct from errors. Verify diagnostic
ownership, C callback boundaries, transaction cleanup and late close errors.
Any change to the public error model needs a separate compatibility decision.

| Step | Status |
|---|---|
| C14a | Original inline result baseline recorded for both drivers |
| C14b | Plain returns and exceptions remain an investigation |
| C14c | Complete. [Unique ownership and deep copies](docs/ERRORS.md#diagnostic-storage) for non-void failures, unchanged inline `result<void>`, [measurements](docs/BENCHMARKS.md#c14c-diagnostic-storage) |

## C18 — Allocator-aware materialization

Both phases are complete. [Caller-owned PMR resources](docs/PMR.md) preserve
the existing execution paths and allocation defaults. See
[D101](docs/DECISIONS.md#d101--caller-owned-memory-resources) and the
[allocation and timing results](docs/PMR.md#measurements).

| Step | Scope |
|---|---|
| C18a | Complete. Ordinary eager SELECT storage and timing baselines for both backends. |
| C18b | Complete. [Counting resource](benchmarks/common/counting_resource.hpp) for client requests, upstream allocation and peak live bytes. |
| C18c | Complete. C++20 [SQLite](include/refql/sqlite/pmr.hpp) and [PostgreSQL](include/refql/postgres/pmr.hpp) text, BLOB and nullable codecs. |
| C18d | Complete. [Generated PMR records](include/refql/pmr.hpp) with persisted C++ names and transformed field types. |
| C18e | Complete. [Resource propagation and exhaustion](tests/mapping/pmr.cpp), [codec checks](tests/shared/pmr_codec.hpp) and [borrowed row copies](tests/shared/views.hpp). |
| C18f | Complete. [Isolated replay](benchmarks/pmr.cpp) with ordinary, direct PMR, monotonic and pool allocation. |
| C18g | Complete. Explicit `refql::pmr::memory_resource{resource, reserve_rows}` with an optional capacity hint and [custom allocator-aware codecs](docs/PMR.md#custom-allocator-aware-codecs). |
| C18h | Complete. CRUD reads, ordered bulk lookup, key vectors and RETURNING. Original key types and transaction rules are preserved. |
| C18i | Complete. Typed and runtime SELECTs, scalar, tuple, named, mapped and grouped projections, dynamic rows and batches. |
| C18j | Complete. Per-execution prepared results, owning streams, single-row queries and reusable raw-row decoders. |
| C18k | Complete. Async conveniences, prepared jobs, bounded streams and [lifetime and failure tests](tests/query/pmr_mapping.cpp). |
| C18l | Complete. [End-to-end benchmarks](docs/PMR.md#end-to-end-results) on both drivers with pools and arenas, including SQLite growth without a row hint. |

## C19 — Compilation cost and executable size

Planned. Measure build time, template instantiations and binary size for representative applications before choosing optimizations.

## C20 — Randomized differential testing

Planned. Generate reproducible typed and dynamic queries over bounded datasets. Compare SQLite and PostgreSQL against independent C++ results where semantics agree and retain failing seeds.

## C21 — Runtime AST construction

Reduce construction and storage costs observed in the [M28 comparison](docs/benchmarks/m28.md).
Keep typed projections, dynamic composition, caller-owned PMR node storage,
ordered bindings and prepared shape checks. See [D116](docs/DECISIONS.md#d116--runtime-projection-ownership-and-tree-growth)
and the comparisons with `257c801` for [C21a–C21c](docs/benchmarks/c21.md)
and [C21d–C21e](docs/benchmarks/c21de.md).

| Step | Scope | Status |
|---|---|---|
| C21a | Keep resolved fields as column coordinates. Transfer compatible trees into projections and retain the binders separately, including CASE, aggregates and windows. | Complete |
| C21b | Reserve the known scalar node count before emission, including nested aggregate arguments and filters. Check an exact-fit caller arena. | Complete |
| C21c | Reserve a subtree and its parent together during dynamic composition. Preserve geometric growth for deep chains and check the node index limit before allocation. | Complete |
| C21d | Pass the owned right predicate to the internal append operation by rvalue reference. Preserve public lvalue reuse and operand order. | Complete |
| C21e | Link complete AND and OR subtrees directly in dynamic predicates and repeated runtime HAVING clauses. Preserve PMR storage, index checks and generic validation. | Complete |
| C21f | Specialize structural validation for Boolean nodes. Retain the shared validator until measurements justify a second implementation. | Deferred |

## O1–O7 — Runtime optimization pass

| Increment | Delivered behavior |
|---|---|
| O1 | One record layout per execution for stable readers |
| O2 | Exact buffered row and parameter reservations, moving from disposable IN inputs |
| O3 | Linear, iterative SQL predicate rendering |
| O4 | Checked borrowed row access and combined PostgreSQL nullable reads |
| O5 | Borrowing and consuming dynamic values, projection transfer and incremental HAVING slots |
| O6 | Explicit reusable CRUD handles for SQLite and PostgreSQL |
| O7 | Prepared and checked application benchmarks, [results and reassessment](docs/OPTIMIZATIONS.md) |

## P1–P3 — PostgreSQL materialization

| Increment | Delivered behavior |
|---|---|
| P1 | Allow native index ordering for primary keys that cannot be NULL-extended |
| P2 | Direct checked binary extraction for required and nullable fields |
| P3 | Result-owned column type metadata for buffered binary reads of at least 16 rows |

See the [measurements and reassessment](docs/POSTGRES_MATERIALIZATION.md#p3-results)
for the cache threshold and the decision to defer P4 (row-view reuse).

## S1–S4 — SQLite materialization

| Increment | Delivered behavior |
|---|---|
| S1 | Combined NULL and storage checks for the four primitive readers and built-in optional codecs |
| S2 | Direct lifetime, generation and bounds checks without intermediate statement results |
| S4a | Shared checked primitive extraction with a compact status for built-in codecs |
| S4b | Direct eager row callbacks with the same statement advancement as manual and lazy reads |

S3 (caching the column count) is omitted based on the
[stepping measurements](docs/SQLITE_MATERIALIZATION.md#s3-reassessment).
S4c (decoding into vector elements) remains deferred. See the
[S4 comparison](docs/SQLITE_MATERIALIZATION.md#s4-checked-extraction-and-eager-reads).

## C1 — Dynamic projection lookup and storage

| Increment | Status and deliverable |
|---|---|
| C1a | Complete. Checked, reusable field positions for owning rows and batch views |
| C1b.1 | Complete. Move-only batch, borrowed row views, constant-time lookup and explicit owning copies |
| C1b.2 | Complete. `execute_batch` shares SELECT validation, decoding and ADL dispatch on both backends |
| C1b.3 | Complete. [Lookup and materialization benchmarks](docs/DYNAMIC_PROJECTION_PERFORMANCE.md#implemented-apis) |
| C1c | Deferred. Inline slots increase row size and relocation costs for narrow projections |

The [runtime projection guide](docs/DYNAMIC_PROJECTIONS.md) describes the
ownership choices. Runtime grouping keys keep their existing owning rows.

## B1 — Bulk inserts

| Increment | Status and deliverable |
|---|---|
| B1a | Complete. Bound multi-row inserts with checked supplied keys in input order |
| B1b | Complete. Generated keys use one statement execution per input for reliable association |
| B1c | Complete. Move-only prepared bulk operations for a fixed input count |

See the [bulk insert contract](docs/CRUD.md#bulk-inserts) and
[shared tests](tests/shared/bulk.hpp). Transactions remain explicit.

## C2 — Reusable raw record decoder

Complete. [Raw decoding](docs/MAPPING.md#reusing-a-raw-record-decoder)
retains one checked column layout and automatically resolves it again on a
new SQLite execution or PostgreSQL result. See the [B1 and C2 benchmarks](docs/BULK_AND_DECODING.md).

## C4 — Prepared SELECT queries

| Increment | Status and deliverable |
|---|---|
| C4a | Complete. Move-only operation with ADL preparation and eager execution on both backends |
| C4b | Complete. Checked runtime clauses, projection order, IN lengths and paging |
| C4c | Complete. Joined, grouped, named and runtime projections, including C1 batches |
| C4d | Complete. [Recovery and compatibility tests](tests/shared/prepared_select.hpp), [non-SQL dispatch](tests/query/dispatch.cpp) and [benchmarks](docs/PREPARED_SELECT_PERFORMANCE.md) |
| C4e | Complete. Prepared streams with independent cursor lifetime and cleanup |

Use an ordinary query with new values for each execution. See the
[API and dispatch diagram](docs/PREPARED_SELECT.md).

## B2 — Count-only bulk inserts

Complete on SQLite and PostgreSQL. [`insert_many(db, rows, refql::without_keys)`](docs/CRUD.md#when-only-the-count-matters)
returns the affected row count. Generated and supplied keys both support
multi-row groups when there are columns to bind. B1 retains its ordered
key contract. See the [shared tests](tests/shared/bulk.hpp) and
[benchmark comparison](docs/BULK_COUNTS.md).

## B3 — Pipelined PostgreSQL inserts

| Increment | Status and deliverable |
|---|---|
| B3a | Complete. Generated-key policy overloads, indexed writer and [non-SQL ADL coverage](tests/crud/dispatch.cpp) |
| B3b | Complete. [Nonblocking libpq executor](src/postgres/pipeline.cpp), exclusive session guard and shared deferred cleanup |
| B3c | Complete. [One-shot and prepared operations](docs/PIPELINED_INSERTS.md) with ordered keys in a caller-owned transaction |
| B3d | Complete. [Recovery tests](tests/postgres/pipeline.cpp) for aborted and healthy transactions, savepoints, late errors and transport failure |
| B3e | Complete. [Native and refql benchmarks](docs/PIPELINE_PERFORMANCE.md), window sizes 8–128 and client peak memory |
| B3f | Complete. [Runtime window policy](docs/PIPELINED_INSERTS.md#choosing-a-window) for one-shot and prepared operations |
| B3g | Complete. [Socket waits through libpq 17](src/postgres/pipeline.cpp) in the driver and native benchmark |
| B3h | Complete. [Window and session loss tests](tests/postgres/pipeline.cpp), public API sweep and [repeat measurements](docs/PIPELINE_PERFORMANCE.md) |

The policy is opt-in. Use `refql::postgres::pipelined{}` for 64 commands
per window or `refql::postgres::pipelined{32}` to limit it to 32. B1 and
B2 keep their existing execution and transaction semantics.

## C5 — Composable execution policies

| Increment | Status and deliverable |
|---|---|
| C5a | Complete. [Policy concept, categories and owning sets](include/refql/policy.hpp) |
| C5b | Complete. [Flat composition and type-based access](tests/cpp/policy.cpp) with compile-time category checks |
| C5c | Complete. [PostgreSQL pipeline adapter](include/refql/postgres/operations.hpp) and [two-policy non-SQL backend](tests/crud/dispatch.cpp) |
| C5d | Complete. [Negative compilation](tests/cpp/invalid_policy.cpp), [backend compatibility](tests/postgres/both.cpp) and [runtime settings](tests/postgres/pipeline.cpp) |
| C5e | Complete. [Usage and extension guide](docs/POLICIES.md) and [regression measurements](docs/POLICY_PERFORMANCE.md) |

The PostgreSQL pipeline accepts its original option or a singleton policy
set. The test backend demonstrates two settings in either order. B5 extends
composition to common bulk operations.

## B4 — SQLite generated keys through rowids

| Increment | Status and deliverable |
|---|---|
| B4a | Complete. [SQLite key policy](include/refql/sqlite/policy.hpp), singleton sets and ordered ADL overloads |
| B4b | Complete. [Per-execution alias verification](src/sqlite/rowid.cpp) in the caller's transaction with [shared schema rules](src/sqlite/rowid.hpp) |
| B4c | Complete. [Move-only operation and key reader](include/refql/sqlite/operations.hpp), direct change checks and input order |
| B4d | Complete. [One-shot and prepared tests](tests/crud/rowid.cpp) for trigger effects, failures, reuse and transaction recovery |
| B4e | Complete. WAL schema replacement, [negative compilation](tests/crud/invalid_rowid.cpp) and [backend compatibility](tests/postgres/both.cpp) |
| B4f | Complete. [Usage and limitations](docs/ROWID_KEYS.md), [batch sizes, preparation and verification costs](docs/ROWID_PERFORMANCE.md) |

Use `refql::sqlite::rowid_keys{}` for generated-key batches in an explicit
transaction. Default inserts retain `RETURNING` and autocommit support.

## B5 — Bulk result policies and backend group sizing

| Increment | Status and deliverable |
|---|---|
| B5a | Complete. Common [key retrieval category, `without_keys` and `batch_size`](include/refql/policy.hpp) |
| B5b | Complete. [Unified insert API](docs/CRUD.md#when-only-the-count-matters) with compile-time result types and compatible policy sets |
| B5c | Complete. [ADL preferences and hard limits](docs/BACKENDS.md#bulk-inserts-and-raw-decoding) for SQLite and PostgreSQL |
| B5d | Complete. [Reusable grouped inserts](include/refql/crud.hpp) for keys and counts with fixed statement shapes |
| B5e | Complete. [Failure boundaries and reuse](tests/shared/bulk.hpp), [ADL sizing](tests/crud/dispatch.cpp), [SQLite limits](tests/crud/bulk.cpp) and [PostgreSQL statement triggers](tests/postgres/bulk.cpp) |
| B5f | Complete. [Group size guide](docs/CRUD.md#choosing-a-group-size), [benchmark sweep](benchmarks/common/group_sizes.hpp) and [results](docs/GROUP_PERFORMANCE.md) |

Use `insert_many(db, rows, refql::without_keys)` for the former count-only
operation. Omit sizing to keep the 128-row cap. Opt in to the backend
preference with `refql::batch_size{}` or pass a positive maximum.
Changing statement boundaries can affect triggers and autocommit failures.

## B6 — Bulk updates and erases

| Increment | Status and deliverable |
|---|---|
| B6a | Complete. [Count-returning one-shot and prepared APIs](docs/CRUD.md#bulk-updates-and-erases), distinct keys and sizing policies |
| B6b | Complete. [ADL capacity and statement preparation](docs/BACKENDS.md#bulk-inserts-and-raw-decoding), shared binding and affected counts |
| B6c | Complete. [SQLite statement reuse](src/sqlite/crud.cpp) and [PostgreSQL typed VALUES and IN](src/postgres/crud.cpp) |
| B6d | Complete. [Common tests](tests/shared/changes.hpp) for duplicates, missing rows, rollback, binding errors and reuse |
| B6e | Complete. [Prepared loops and grouped changes](benchmarks/common/changes.hpp) and [measurements](docs/BULK_WRITE_PERFORMANCE.md) |

## B7 — PostgreSQL binary COPY

| Increment | Status and deliverable |
|---|---|
| B7a | Complete. [Count-only policy composition](docs/POLICIES.md#using-postgresql), indexed ADL writer and reusable plan |
| B7b | Complete. [Driver](src/postgres/copy.cpp) with table locking, physical type verification and bounded transmission |
| B7c | Complete. Exclusive session, abort, drain, deferred cleanup and connection loss handling |
| B7d | Complete. [Integration tests](tests/postgres/copy.cpp) for types, large fields, triggers, savepoints, schema changes and recovery |
| B7e | Complete. [Import guide](docs/BINARY_COPY.md), [benchmarks](benchmarks/postgres/copy.hpp) and [comparison with grouped inserts](docs/BULK_WRITE_PERFORMANCE.md) |

## B8 — Ordered bulk lookups

Complete on both backends. [One-shot and reusable lookups](docs/CRUD.md#bulk-lookups)
preserve duplicate keys, misses and input order across bounded groups.
See [D057](docs/DECISIONS.md#d057--ordered-bulk-lookups),
[shared coverage](tests/shared/changes.hpp) and
[measurements](docs/LOOKUP_AND_MUTATION_PERFORMANCE.md).

## B9 — Filtered updates and erases

Complete on both backends. [Typed and dynamic chains](docs/MUTATIONS.md)
support checked assignments, SELECT predicates, explicit whole-table changes
and reusable plans. See [D058](docs/DECISIONS.md#d058--explicit-scope-for-single-table-mutations),
[shared coverage](tests/shared/mutation.hpp) and
[measurements](docs/LOOKUP_AND_MUTATION_PERFORMANCE.md).

## C8 — Borrowed projections

Complete on SQLite and PostgreSQL. Other pending optimizations remain deferred.

| Step | Outcome |
|---|---|
| C8a | [GCC 16.2 aggregate generation probe](tests/cpp/define_aggregate.cpp) and [generated view types and ownership conversion](include/refql/view.hpp) |
| C8b | [Synchronous traversal](docs/BORROWED_VIEWS.md) for one-shot and prepared SELECTs with typed outputs and dynamic filters |
| C8c | [Both backend readers](docs/BACKENDS.md), [lifetime rules](docs/LIFETIMES.md#borrowed-projections), [shared tests](tests/shared/views.hpp) and [decision](docs/DECISIONS.md#d059--borrowing-text-and-binary-values-for-one-callback) |
| C8d | [Small rows, BLOB inspection, hashing and selective retention](benchmarks/common/views.hpp) and [measurements](docs/VIEW_PERFORMANCE.md) |

## C10 — Shared SQL builder

Complete for SELECT, predicates, aggregates, CRUD and grouped writes on both backends. See the [builder](src/sql/builder.hpp) and [rendering tests](tests/query/sql_builder.cpp).

## B11 — Direct PostgreSQL bulk execution

Complete for one-shot lookups, updates and erases fitting one group. [Driver](src/postgres/crud.cpp) and [dispatch tests](tests/postgres/changes.cpp).

## C6 — Keyset pagination

Complete for typed and runtime ordering on a single keyed source. See the [guide](docs/KEYSET.md), [shared tests](tests/shared/keyset.hpp) and [page benchmarks](benchmarks/common/workloads.hpp).

## P5 — Index-friendly PostgreSQL ordering

Complete for required columns of the root and inner-joined sources. See the [ordering contract](docs/POSTGRES.md) and [renderer tests](tests/postgres/grouping.cpp).

## C11 — Composite indexes

Complete for non-unique, ascending indexes. Both backends create, preview and verify ordered column lists. See the [annotation guide](docs/SCHEMA.md#composite-indexes) and [shared tests](tests/shared/indexes.hpp).

## C6.1 — Composite keyset comparisons

Complete for typed and runtime ordering on both backends. C6.2 covers mixed directions and nullable columns. See the [guide](docs/KEYSET.md#composite-keyset-comparisons), [tests](tests/shared/keyset.hpp) and [P5, C11 and C6.1 measurements](docs/ORDERED_PAGES.md).

## P6 — PostgreSQL index bounds for expanded page predicates

Complete for two required integer fields in matching order with the primary key last.

| Step | Delivered |
|---|---|
| P6a | Exact predicate and ordering checks in the [PostgreSQL renderer](src/postgres/query.cpp) |
| P6b | Ascending and descending row bounds reusing the three original comparison parameters |
| P6c | [Rendering, independent inputs, generic prepared plans and fallback tests](tests/postgres/ordered_guard.cpp) |
| P6d | [PostgreSQL before and after measurements](docs/ORDERED_PAGES.md#p6--postgresql-index-bounds) |

## B12 — PostgreSQL lateral lookups

Complete as an opt-in strategy. The ordinary join and all group sizes
remain unchanged by default. See [D067](docs/DECISIONS.md#d067--opt-in-postgresql-lateral-lookups).

| Step | Delivered |
|---|---|
| B12a | [Correlated left join](src/postgres/crud.cpp) with typed keys and duplicate-match detection |
| B12b | [`postgres::lateral_lookup{}`](docs/CRUD.md#bulk-lookups) alone or with `batch_size`, selected through ADL |
| B12c | Single-group direct execution and prepared full and tail groups for one-shot and reusable lookups |
| B12d | [Dispatch, ordering, ownership, errors and rollback](tests/postgres/lateral.cpp) and [backend exclusions](tests/postgres/both.cpp) |
| B12e | [Benchmark](benchmarks/postgres/lookups.cpp) and [plans and timings](docs/LATERAL_LOOKUPS.md) across five table sizes |

## C12 — C++ branch prediction

Complete. [`REFQL_LIKELY` and `REFQL_UNLIKELY`](include/refql/refql.hpp)
use standard statement attributes on GCC and Clang when supported and
expand to nothing otherwise. See the [compiler probes](tests/cpp/branch_hints.cpp)
and [branch hint measurements](docs/BRANCH_HINTS.md).

| Step | Delivered |
|---|---|
| C12a | Mark error paths in [record decoding](include/refql/detail/mapping.hpp) on both backends |
| C12b | Mark failed [PostgreSQL binary reads](include/refql/postgres/codec.hpp) while leaving optional NULL values unhinted |
| C12c | Mark [SQLite binding failures](src/sqlite/statement.cpp) for invalid statement state, parameter index or value |
| C12d | Mark [PostgreSQL binding failures](src/postgres/execution.cpp) for invalid slot, type or payload length |
| C12e | Audit M12–M14 and mark [window validation failures](docs/BRANCH_HINTS.md#window-validation) in the shared SQL generator |

## P7 — PostgreSQL chunked streaming

Complete for one-shot and prepared SELECTs. The default stays single-row.
See [D068](docs/DECISIONS.md#d068--postgresql-chunked-streaming) and
[D069](docs/DECISIONS.md#d069--optional-active-waiting-between-postgresql-chunks).

| Step | Delivered |
|---|---|
| P7a | [`postgres::chunked{n}`](docs/STREAMING.md#postgresql-chunked-streaming) and constrained ADL dispatch |
| P7b | [Cursor](src/postgres/query.cpp) with one libpq result per chunk for owning and borrowed reads |
| P7c | Per-step row expiration, error propagation and draining on close |
| P7d | [Boundary, lifetime, prepared reuse and error tests](tests/postgres/chunked.cpp) |
| P7e | [Scan benchmarks](benchmarks/postgres/stream.cpp) and [CPU, elapsed time, latency and memory results](docs/CHUNKED_STREAMING.md) |
| P7f | Complete. Optional [active waiting between chunks](docs/STREAMING.md#active-waiting-between-chunks), [tests](tests/postgres/chunked.cpp) and [wait budget comparison](docs/CHUNKED_STREAMING.md#p7f--active-waiting). Existing waits remain blocking by default. |

## B13 — PostgreSQL bulk update and erase plans

Complete. Keep ordinary updates, erases and group sizes as the defaults.
See [D070](docs/DECISIONS.md#d070--optional-postgresql-update-key-prefilter).

| Step | Delivered |
|---|---|
| B13a | [Target key restriction](src/postgres/crud.cpp) reusing the typed VALUES parameters |
| B13b | [`postgres::key_prefilter{}`](docs/CRUD.md#bulk-updates-and-erases) for integer keys, optional `batch_size`, direct and prepared ADL paths |
| B13c | [SQL shape, key validation, reuse and rollback tests](tests/postgres/prefilter.cpp) and [backend exclusions](tests/postgres/both.cpp) |
| B13d | [Update and erase benchmark](benchmarks/postgres/changes.cpp) and [plans and timings](docs/KEY_PREFILTER.md) across five table sizes |

## C11.1 — Directional composite indexes

Complete on SQLite and PostgreSQL. Plain names keep their original defaults.

| Step | Delivered |
|---|---|
| C11.1a | [Explicit asc and desc terms](docs/SCHEMA.md#composite-indexes), compile-time validation and ordered metadata |
| C11.1b | DDL, [catalog checks](tests/shared/indexes.hpp) and portable NULL placement for explicit directions |

## C6.2 — Indexed mixed and nullable keyset pages

Complete on both backends. [Guide](docs/KEYSET.md#mixed-orders-and-nullable-fields) and [decision](docs/DECISIONS.md#d073--disjoint-keyset-ranges).

| Step | Delivered |
|---|---|
| C6.2a | [Typed and dynamic boundaries](include/refql/query/keyset.hpp), forward and reverse index matching and shared slots |
| C6.2b | [SQLite compound SELECT](src/sql/keyset.hpp) with a single-filter fallback |
| C6.2c | PostgreSQL ordered and limited branches with a final page limit |
| C6.2d | [Boundary, projection, prepared, streaming and borrowed view tests](tests/shared/keyset.hpp) |
| C6.2e | [Early, deep and NULL cursor measurements](docs/ORDERED_PAGES.md#directional-keyset-pages) |

## B14 — Relationship batch sizing and junction plans

Deferred. Keep the existing 128-parent cap and backend parameter limits.
The [matched benchmarks](docs/BENCHMARKS.md#m23-relationship-loading)
cover a single junction and multiple sibling collections. If revisited,
extend coverage to sparse and randomized targets before evaluating
configurable batch sizes, PostgreSQL plan estimates for partial batches
or join elimination for key-only projections. Larger batches helped
dense reads but could make a small selection scan the entire target table.

## S5 — SQLite relationship indexes and table layout

Deferred. Covering indexes and `WITHOUT ROWID` showed modest, schema-specific
gains in the junction workload. Keep current schema defaults. Revisit
layout guidance when a representative application needs it.

## S6 — SQLite checked arithmetic

| Step | Scope | Status |
|---|---|---|
| S6a | Select unary value and divisor checks by mapped domain when rendering SQLite SQL. Keep the original three-argument function available. | Complete |
| S6b | Skip redundant result checks on CASE, COALESCE and NULLIF when their inputs already guarantee the domain. Preserve divisor and branch checks. | Complete |
| S6c | Fuse validation with arithmetic in SQLite callbacks. | Deferred |

The [independent and combined measurements](docs/BENCHMARKS.md#s6-sqlite-checked-arithmetic)
show most of the benefit comes from S6a. Revisit S6c if a real workload
spends substantial time in a narrow set of integer operations. The
prototype covered only 32-bit addition and multiplication.

## S7 — SQLite JSON extraction

| Step | Scope | Status |
|---|---|---|
| S7a | Extract one JSON token with `->` on SQLite 3.38+ and check integer syntax and range in a single callback. Keep divisor checks. | Complete |
| S7b | Decode booleans from one `json_type` result, preserving missing, null and wrong-kind behavior. | Complete |
| S7c | Use `jsonb_extract` on SQLite 3.45+ to distinguish strings from containers by storage class. Keep the existing fallback on older runtimes. | Complete |

See the [decoder comparisons](tests/sqlite/checked.cpp) and
[plain and checked SQL measurements](docs/benchmarks/m33.md#s7-and-p10).

## P8 — PostgreSQL one-shot writes

| Step | Scope | Status |
| --- | --- | --- |
| P8a | Share [libpq pipeline transport](src/postgres/transport.cpp) with ordered inserts and native pipelines. | Complete |
| P8b | Prepare and describe in one exchange, retaining exact server-inferred parameter checks. | Complete |
| P8c | Queue execution and close with separate Sync boundaries and drain both before decoding. | Complete |
| P8d | Use optional ADL dispatch on ephemeral INSERT, UPSERT, INSERT SELECT and UPDATE or DELETE RETURNING handles, including dynamic builders, PMR and async calls. | Complete |
| P8e | [Test](tests/postgres/oneshot.cpp) error recovery, cancellation, deferred constraints, parameter mismatch, lifetime and [schema drift](tests/postgres/relational.cpp). | Complete |
| P8f | [Benchmark](docs/BENCHMARKS.md#p8-postgresql-one-shot-writes) one-shot writes, explicit preparation and a reused plan. | Complete |
| P8g | Opt-in direct execution for trusted schemas. Client-supplied parameter types can permit implicit assignment casts. | Deferred |

See [D111](docs/DECISIONS.md#d111--postgresql-one-shot-writes) for the
protocol and ownership decisions.

## P9 — PostgreSQL decimal aggregates

| Step | Scope | Status |
|---|---|---|
| P9a | Check the physical coefficient type once per aggregate with a demand-driven PostgreSQL InitPlan. Share the direct SUM path across typed and dynamic fields. | Complete |
| P9b | Count non-NULL field values directly when SUM already validates the same inputs. Preserve computed inputs, filters and window frames. | Complete |
| P9c | Project the wide sum and count once for eligible averages, then apply exact scaling and rounding in the outer query. | Complete |

See [D121](docs/DECISIONS.md#d121--postgresql-decimal-aggregates),
[regression tests](tests/postgres/decimal_aggregates.cpp) and the
[before and after comparison](docs/benchmarks/m32.md#p9-postgresql-decimal-aggregates).

## P10 — PostgreSQL JSON extraction

| Step | Scope | Status |
|---|---|---|
| P10a | Decode JSON and JSONB booleans in a simple CASE over the extracted token. Inspect the kind again only for errors. | Complete |
| P10b | Extract integers from nonempty JSON paths once, preserving lexical checks, range errors and rejection of quoted numbers. | Complete |
| P10c | Reduce duplicate JSONB integer lookups. A direct cast rounds fractions and the safe alternatives showed no consistent gain. | Deferred |

See [D123](docs/DECISIONS.md#d123--checked-json-extraction),
[shared tests](tests/query/json.cpp) and [measurements](docs/benchmarks/m33.md#s7-and-p10).

## Cross-cutting learning track

Use the milestones to learn concepts, constant evaluation, ranges, `std::expected`, reflection, annotations, expansion statements, and query expression templates in their natural contexts. Explore modules, coroutines, explicit object parameters, structured-binding packs, and sender/receiver execution as optional experiments. In particular, wrapping synchronous SQLite calls in coroutines does not inherently create non-blocking database I/O; any async layer must have explicit execution and cancellation semantics.

## Progress tracking

| Milestone | Status |
|---|---|
| M0 — Toolchain | Complete ([verified probes](docs/DEVELOPMENT.md#verified-toolchain-probes)) |
| M1 — RAII | Complete ([driver](docs/SQLITE.md), [tests](tests/sqlite/)) |
| M2 — Codecs | Complete ([contract](docs/CODECS.md), [tests](tests/sqlite/codec.cpp)) |
| M3 — Reflection mapping | Complete ([contract](docs/MAPPING.md), [tests](tests/mapping/)) |
| M4 — Schema | Complete ([contract](docs/SCHEMA.md), [tests](tests/schema/)) |
| M4.1 — Foreign keys | Complete ([contract](docs/SCHEMA.md#foreign-keys), [tests](tests/schema/foreign_key.cpp)) |
| M4.2 — Schema validation | Complete ([contract](docs/VALIDATION.md), [tests](tests/schema/validation.cpp)) |
| M5 — CRUD | Complete ([contract](docs/CRUD.md), [backend design](docs/BACKENDS.md), [tests](tests/crud/), [example](examples/basic/)) |
| M6a — Typed queries with runtime operands | Complete ([contract](docs/QUERY.md), [tests](tests/query/)) |
| M6b — Dynamic queries and runtime fields | Complete ([contract](docs/DYNAMIC.md), [tests](tests/query/dynamic.cpp)) |
| M7a — Typed projections and eager results | Complete ([contract](docs/PROJECTIONS.md), [tests](tests/query/projection.cpp)) |
| M7b — Runtime-selected projections | Complete ([contract](docs/DYNAMIC_PROJECTIONS.md), [tests](tests/query/dynamic_projection.cpp)) |
| M7c — Lazy result sets | Complete ([contract](docs/STREAMING.md), [SQLite tests](tests/query/streaming.cpp), [ADL tests](tests/query/streaming_dispatch.cpp)) |
| M8a.1 — Relationship descriptors and qualified sources | Complete ([contract](docs/SOURCES.md), [tests](tests/query/sources.cpp)) |
| M8a.2 — Foreign-key joins | Complete ([contract](docs/JOINS.md), [tests](tests/query/joins.cpp)) |
| M8a.3 — Joined projections and runtime composition | Complete ([contract](docs/JOINED_QUERIES.md), [tests](tests/query/joined_queries.cpp)) |
| M8b.1 — Aggregate expressions | Complete ([contract](docs/AGGREGATES.md), [tests](tests/query/aggregates.cpp)) |
| M8b.2 — Typed grouping and HAVING | Complete ([contract](docs/GROUPING.md), [tests](tests/query/grouping.cpp)) |
| M8b.3 — Runtime grouping and combined queries | Complete ([contract](docs/DYNAMIC_GROUPING.md), [tests](tests/query/dynamic_grouping.cpp)) |
| M9 — Schema inspection and maintenance utilities | Complete ([contract](docs/MAINTENANCE.md), [schema tests](tests/schema/), [driver tests](tests/sqlite/), [example](examples/maintenance/)) |
| M10 — Optional PostgreSQL backend | Complete ([guide](docs/POSTGRES.md), [tests](tests/postgres/)) |
| M11a — Benchmarks | Complete ([methodology](docs/BENCHMARKS.md), [sources](benchmarks/)) |
| M11b — Documentation and examples | Complete ([API](docs/API.md), [examples](examples/README.md)) |
| M11c — Packaging | Complete ([local packages](docs/PACKAGING.md), [MIT License](LICENSE)) |
| M11d — Installed consumer verification | Complete ([test](tests/package/verify.cmake)) |
| M12 — Common refql additions | Complete ([guide](docs/RELATIONS.md), [tests](tests/shared/relations.hpp)) |
| M13 — Relational queries and writes | Complete ([guide](docs/RELATIONAL_QUERIES.md), [tests](tests/shared/relational.hpp)) |
| M14 — Common table expressions and window functions | Complete ([guide](docs/ANALYTICS.md), [tests](tests/shared/analytics.hpp)) |
| M15 — Native SQLite expansion | Complete ([guide](docs/SQLITE_NATIVE.md), [tests](tests/sqlite/)) |
| M16 — Native PostgreSQL expansion | Complete ([guide](docs/POSTGRES_NATIVE.md), [tests](tests/postgres/)) |
| M17 — C++20 native drivers | Complete. [Native C++20 builds](docs/PACKAGING.md#standalone-c20-builds) and C++26 mapping |
| M18 — Composite keys and relationships | Complete ([guide](docs/COMPOSITE_KEYS.md)) |
| M19 — Connection factories and synchronous pooling | Complete ([factories](docs/CONNECTION_FACTORIES.md), [pools](docs/CONNECTION_POOLS.md), [benchmarks](docs/BENCHMARKS.md#m19-synchronous-pools)). |
| M20 — Optional asynchronous execution | M20a–M20k and M20.1 complete ([guide](docs/ASYNC.md), [measurements](docs/BENCHMARKS.md#m20-asynchronous-execution)). |
| M21 — Optimistic concurrency control | Deferred |
| M22 — Observability, tracing and runtime statistics | Deferred |
| M23 — Relationship loading | M23a–M23s complete ([guide](docs/RELATIONSHIP_LOADING.md), [measurements](docs/BENCHMARKS.md#m23-relationship-loading)). |
| M24 — Relationship predicates | M24a–M24o complete ([guide](docs/RELATIONSHIP_PREDICATES.md), [measurements](docs/BENCHMARKS.md#m24-relationship-predicates)). |
| M25 — Composable SQL expressions | M25a–M25v complete ([grouping](docs/GROUPING.md#computed-keys-and-having), [aggregates](docs/AGGREGATES.md#computed-inputs-and-filters), [windows](docs/ANALYTICS.md#computed-window-inputs), [writes and correlations](docs/RELATIONAL_QUERIES.md#computed-writes), [execution](docs/RELATIONAL_QUERIES.md#running-computed-queries) and [benchmarks](docs/BENCHMARKS.md#m25-composable-expressions)). |
| M26 — Conditional and expression-based upserts | M26a–M26e complete ([guide](docs/RELATIONAL_QUERIES.md#conditional-upserts), [decision](docs/DECISIONS.md#d110--conditional-upserts), [benchmarks](docs/BENCHMARKS.md#m26-conditional-upserts)). |
| M27 — SQL expression trees and parsing | M27a–M27p complete ([guide](docs/AST.md), [benchmarks](docs/BENCHMARKS.md#m27-sql-expression-trees)). |
| M28 — AST-based query renderers | [M28a–M28j](#m28--ast-based-query-renderers) complete. [Paired renderer measurements](docs/benchmarks/m28.md). |
| M29 — Database defaults, partial inserts and generated columns | [M29a–M29r](#m29--database-defaults-partial-inserts-and-generated-columns) complete. [SQL comparison](docs/benchmarks/m29.md). |
| M30 — CHECK constraints, partial indexes and expression indexes | [M30a–M30q](#m30--check-constraints-partial-indexes-and-expression-indexes) complete. [SQL comparison](docs/benchmarks/m30.md). |
| M31 — Date, time and duration expressions | [M31a–M31r](#m31--date-time-and-duration-expressions) complete. [SQL comparison](docs/benchmarks/m31.md). |
| M32 — Exact decimals and monetary values | [M32a–M32r](#m32--exact-decimals-and-monetary-values) complete. [SQL comparison](docs/benchmarks/m32.md). |
| M33 — JSON storage, extraction and manipulation | [M33a–M33t](#m33--json-storage-extraction-and-manipulation) complete. [SQL comparison](docs/benchmarks/m33.md). |
| M34 — Full-text search | Planned |
| M35 — Advanced window frames and ordered set operations | Planned |
| C13 — Optional storage | Deferred |
| C14 — Results and exceptions | C14c complete. [Measurements](docs/BENCHMARKS.md#c14c-diagnostic-storage) |
| C18 — Allocator-aware materialization | C18a–C18l complete ([guide and measurements](docs/PMR.md)). |
| C19 — Compilation cost and executable size | Planned |
| C20 — Randomized differential testing | Planned |
| C21 — Runtime AST construction | [C21a–C21e](#c21--runtime-ast-construction) complete. C21f deferred. [Renderer measurements](docs/benchmarks/c21de.md). |
| O1–O7 — Runtime optimization | Complete ([measurements](docs/OPTIMIZATIONS.md)) |
| P1–P3 — PostgreSQL materialization | Complete ([measurements](docs/POSTGRES_MATERIALIZATION.md)) |
| S1–S2, S4a–S4b — SQLite materialization | Complete ([measurements](docs/SQLITE_MATERIALIZATION.md)) |
| C1 — Dynamic projections | C1a and C1b complete. C1c deferred ([measurements](docs/DYNAMIC_PROJECTION_PERFORMANCE.md)) |
| B1 — Bulk inserts | Complete ([measurements](docs/BULK_AND_DECODING.md)) |
| C2 — Raw record decoder | Complete ([tests](tests/shared/decoder.hpp)) |
| C4 — Prepared SELECTs | Complete ([measurements](docs/PREPARED_SELECT_PERFORMANCE.md)) |
| B2 — Count-only bulk inserts | Complete ([measurements](docs/BULK_COUNTS.md)) |
| B3 — Pipelined PostgreSQL inserts | Complete ([measurements](docs/PIPELINE_PERFORMANCE.md)) |
| C5 — Composable execution policies | Complete ([guide](docs/POLICIES.md), [measurements](docs/POLICY_PERFORMANCE.md)) |
| B4 — SQLite generated keys through rowids | Complete ([guide](docs/ROWID_KEYS.md), [measurements](docs/ROWID_PERFORMANCE.md)) |
| B5 — Bulk result policies and group sizing | Complete ([guide](docs/CRUD.md#choosing-a-group-size), [measurements](docs/GROUP_PERFORMANCE.md)) |
| B6 — Bulk updates and erases | Complete ([guide](docs/CRUD.md#bulk-updates-and-erases), [measurements](docs/BULK_WRITE_PERFORMANCE.md)) |
| B7 — PostgreSQL binary COPY | Complete ([guide](docs/BINARY_COPY.md), [measurements](docs/BULK_WRITE_PERFORMANCE.md)) |
| B8 — Ordered bulk lookups | Complete ([guide](docs/CRUD.md#bulk-lookups)) |
| B9 — Filtered updates and erases | Complete ([guide](docs/MUTATIONS.md)) |
| C8 — Borrowed projections | Complete ([guide](docs/BORROWED_VIEWS.md), [measurements](docs/VIEW_PERFORMANCE.md)) |
| C10 — Shared SQL builder | Complete |
| B11 — Direct PostgreSQL bulk execution | Complete |
| C6 — Keyset pagination | Complete |
| P5 — Index-friendly PostgreSQL ordering | Complete |
| C11 — Composite indexes | Complete |
| C6.1 — Composite keyset comparisons | Complete |
| P6 — PostgreSQL index bounds for expanded page predicates | Complete |
| B12 — PostgreSQL lateral lookups | Complete ([measurements](docs/LATERAL_LOOKUPS.md)) |
| C12 — C++ branch prediction | C12a–C12e complete ([measurements](docs/BRANCH_HINTS.md)) |
| P7 — PostgreSQL chunked streaming | P7a–P7f complete ([measurements](docs/CHUNKED_STREAMING.md)) |
| B13 — PostgreSQL bulk update and erase plans | Complete ([measurements](docs/KEY_PREFILTER.md)) |
| C11.1 — Directional composite indexes | Complete ([guide](docs/SCHEMA.md#composite-indexes)) |
| C6.2 — Indexed mixed and nullable keyset pages | Complete ([measurements](docs/ORDERED_PAGES.md#directional-keyset-pages)) |
| B14 — Relationship batch sizing and junction plans | Deferred |
| S5 — SQLite relationship indexes and table layout | Deferred |
| S6 — SQLite checked arithmetic | S6a and S6b complete. S6c deferred. |
| S7 — SQLite JSON extraction | [S7a–S7c](#s7--sqlite-json-extraction) complete. |
| P8 — PostgreSQL one-shot writes | P8a–P8f complete. P8g deferred. |
| P9 — PostgreSQL decimal aggregates | [P9a–P9c](#p9--postgresql-decimal-aggregates) complete. |
| P10 — PostgreSQL JSON extraction | [P10a and P10b](#p10--postgresql-json-extraction) complete. P10c deferred. |
