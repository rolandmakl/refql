# refql — Development roadmap

M0 through M7c are complete. M8 is next. The remaining milestones form a proposed sequence. Prefer small increments that can be compiled, tested, and reviewed independently. Do not start a later milestone merely because it appears below.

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

**Acceptance:** verify the actual relationships, nullable references, enforcement, explicit referential actions and compile-time rejection of invalid targets. Join construction remains in M8.

## M4.2 — Read-only schema inspection and validation

**Goal:** compare an entity with an existing SQLite table before using automatic CRUD.

- Compare columns, types, nullability, keys, unique constraints, indexes and foreign keys.
- Return a structured report for differences, separate from inspection failures. Define exact and compatible policies.

**Acceptance:** validate generated and hand-written tables, detect missing tables and mismatches, and preserve existing data. Version tracking and migrations remain in M9.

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

**Goal:** represent common multi-table relational queries without hidden database activity.

- Use M4.1 foreign-key metadata for explicit joins. Add composite-key support as required by a real consumer.
- Extend the expression model with qualified fields, aliases, joins and suitable typed projections.
- Add a supported subset of aggregates and explicit grouped projections, including static grouping fields and validated runtime-selected grouping fields. This can be developed as M8b after M8a joins, or earlier if a consumer requires it and projection contracts are ready.
- Establish result shape for runtime grouping over different key types (variant/dynamic key, constrained compatible projection, or dispatch); handle NULL keys and aggregate types. Do not map grouped `SELECT *` to full entities.

**Acceptance:** demonstrate an explicit relationship and a joined typed result, including nullable columns from an outer join if supported. Verify foreign-key enforcement is enabled where required and test ambiguous names and invalid joins. No implicit lazy-loading or cascade behavior beyond what is explicitly configured in SQL/schema. Demonstrate equivalent static/runtime grouping and `COUNT(*)` results against raw SQL, including nullable keys, runtime fields with different types, invalid field choices and invalid non-aggregate projections.

## M9 — Explicit versioned migrations

**Goal:** safe evolution of durable persisted data.

- Use M4.2 validation reports to check migration preconditions and results.
- Introduce explicit schema versions and migration operations with well-defined transaction and failure behavior.
- Preserve stable SQL names through C++ refactoring; document deliberate cache rebuild workflows separately.

**Acceptance:** migrate a populated old-version fixture to a new schema while preserving data, verify version tracking, and test failed migrations/rollback. Unexpected schema drift is reported. No silent destructive migration.

## M10 — Second backend validation (optional)

**Goal:** validate that the design generalizes beyond SQLite without erasing database differences.

- Use PostgreSQL as the first candidate; choose a driver and verify its supported API and error semantics.
- Implement the minimum second backend needed to exercise a shared subset of reflected mapping and CRUD.
- Refine backend concepts and capability boundaries using actual differences, including parameter syntax, type mapping, generated keys, errors and transaction handling.

**Acceptance:** the same applicable mapping/CRUD tests run against both backends; backend-specific behavior is explicit and documented. SQLite continues to work without PostgreSQL dependencies. Unsupported features are not advertised as portable.

## M11 — Benchmarks, documentation and packaging

**Goal:** credible, consumable library with measured behavior.

- Compare generated mapping with equivalent native prepared statements under matching conditions, including batch sizes and transaction boundaries.
- Record compiler, build flags, SQLite version, workload and limitations. Distinguish runtime and compile-time costs.
- Finalize public examples, build/install/export instructions, supported feature matrix, and license once selected by the owner.

**Acceptance:** reproducible benchmark commands and results; clean consumer build; documented supported features, error/lifetime contracts and known limitations. No unsupported performance or portability claims.

## Cross-cutting learning track

Use the milestones to learn concepts, constant evaluation, ranges, `std::expected`, reflection, annotations, expansion statements, and query expression templates in their natural contexts. Explore modules, coroutines, explicit object parameters, structured-binding packs, and sender/receiver execution as optional experiments. In particular, wrapping synchronous SQLite calls in coroutines does not inherently create non-blocking database I/O; any async layer must have explicit execution and cancellation semantics.

## Progress tracking

| Milestone | Status |
|---|---|
| M0 — Toolchain | Complete ([verified probes](README.md#building-and-testing)) |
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
| M8 — Relationships, joins and grouping | Pending |
| M9 — Migrations | Pending |
| M10 — Additional backend | Optional / pending |
| M11 — Benchmarks and packaging | Pending |
