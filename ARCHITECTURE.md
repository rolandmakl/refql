# refql — Architecture

This document describes the design baseline. The [SQLite driver contracts](docs/SQLITE.md) describe the implemented M1 layer. See `docs/DECISIONS.md` for the status of each significant decision. The project and namespace are `refql`; other public API names and code examples remain provisional.

## 1. System boundary

The library bridges C++ data models and relational databases. Applications supply their own entity types and own their business rules. The terminal email client is the first intended consumer, not a dependency, and its models belong in its own repository.

```mermaid
flowchart TD
    App[Email client or other application] --> API[Public database API]
    API --> Query[Query and CRUD orchestration]
    API --> Driver[Driver / resource wrappers]
    Query --> Meta[Reflected relational metadata]
    Query --> Mapping[Record mapping and codecs]
    Query --> Dialect[SQL dialect]
    Mapping --> Meta
    Mapping --> Driver
    Dialect --> Meta
    Query --> Driver
    Driver --> SQLite[SQLite native API]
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
| SQL dialect | SQL spelling, identifier quoting, placeholders, physical types, dialect features | Connection or transaction state |
| Backend driver | Connect, prepare, bind, step, read, finalize, errors, transactions | Reflected entities or application models |

The reflection and metadata layers must not include `sqlite3.h`. The SQLite driver must not depend on entity declarations or C++ reflection. The dialect is distinct from the driver: dialect code generates SQL; the driver executes it. Implement only the abstractions actually needed by SQLite at first, but keep these roles conceptually separate.

## 3. Public abstraction levels

### Explicit SQL / native wrapper

The lowest layer should be usable without reflection. It owns or borrows connections, statements, transactions, and result views with clear lifetimes. It can execute arbitrary SQL, bind values, iterate rows, and surface useful database error information.

### Reflected object mapping

For ordinary persisted records, generate mapping descriptors from supported fields and annotations. Bind records to prepared statements and reconstruct records from results. Allow hand-written SQL with typed result decoding as well as automatically generated CRUD.

### Typed and dynamic query generation

Build optional expression nodes for reflected fields, comparison operators, Boolean composition, sorting, limits, and projections. Validate entity membership, operand compatibility, and supported operators at compile time when feasible. Lower the expression to SQL and a deterministic list of bound values. The actual statement is prepared and executed only at runtime.

Example intent:

```cpp
int minimum_age = get_minimum_age();
auto q = database.select<User>()
    .where(refql::field<^^User::age> >= minimum_age)
    .order_by<^^User::created_at>(refql::descending)
    .limit(10);
```

The query builder should not make I/O implicit; `.execute()` or an equivalent explicit operation triggers database access. It should not promise that arbitrary SQL or the current live database schema can be fully checked at compile time. See section 7.1 for the static/dynamic query model.

## 4. Reflection and entity metadata

M3 implements the [record descriptor and visitor](include/refql/reflection/record.hpp)
in the SQLite-independent `refql::reflection` target. A static member sequence
supports compile-time expansion and a separate array exposes names at runtime.
The shape check inspects all non-static data members and rejects records with
inaccessible fields to avoid accidental partial mappings. Inheritance and
bit-fields are excluded. The [M3 contract](docs/MAPPING.md) covers the supported
record subset. Table names, constraints and annotation policies remain M4 work.

A reflected entity should conceptually yield:

- Table identity and stable SQL name.
- An ordered sequence of persisted fields, each with a C++ reflection identity, stable SQL column name, C++ type, codec association, and constraints.
- Primary key metadata and generated-value policy, where present.
- Table-level constraints and indexes when supported.

Proposed annotations include `table`, `column`, `primary_key`, `generated`, `unique`, `indexed`, `not_null`, and `transient`. Exact annotation types and syntax remain open. Prefer type-based metadata and explicit compile-time diagnostics for conflicting annotations. `generated` is a logical policy; SQLite-specific `AUTOINCREMENT` should not be assumed to be synonymous with every generated key.

Conservative first-pass behavior:

- Default column names can derive from C++ member names; explicit overrides enable stable SQL names across source refactoring.
- A `transient` field is excluded consistently from schema, SQL generation, binding, and decoding.
- Derive default nullability from supported C++ value types (`std::optional<T>` is nullable); validate conflicting declarations.
- Reject unsupported entities, member types, duplicate SQL names, or unsupported key definitions with actionable diagnostics rather than guessing.
- Do not automatically flatten arbitrary nested objects, process inheritance/private fields, or infer relationships. Add such support only once a concrete use case and contract exist.

Compile-time descriptors must not hold references into ephemeral constant-evaluation storage. Verify lifetime and allocation restrictions of reflection results with the chosen compiler.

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
| Enums / strong types | Explicit codec | Do not assume representation is stable |

SQLite storage classes and column affinities are not the same as a statically enforced C++ type system. Use checked conversions, test mismatches and overflow, and consider STRICT tables where useful without making them a hidden assumption.

The SQLite driver should expose value binding and row reading primitives, while mapping composes them into entity operations. Do not make a backend-neutral variant representation mandatory if direct typed binding is sufficient; revisit this when a second backend demonstrates the need.

M3 binds one anonymous parameter per field in declaration order. It reads
hand-written SQL by exact column name, checking the complete projection before
default construction and field assignment. Missing and duplicate names are
errors even when a field is optional. The mapper delegates each value to its
codec. See [D019](docs/DECISIONS.md#d019--reflected-record-mapping-2026-12-14).

## 6. RAII, errors, and lifetimes

M1 implements [D017](docs/DECISIONS.md#d017--native-sqlite-resource-ownership-and-results-2026-12-14)
in the compiled C++23 target `refql::sqlite`. The [SQLite API](docs/SQLITE.md)
specifies the detailed ownership, threading, error and invalidation contracts.

- Connections and statements are move-only. Statements and transaction guards
  retain internal connection state. Explicit close fails while dependents remain.
- Transaction guards are move-constructible. Commit is explicit and destruction
  attempts rollback for active transactions. Connections are thread-confined.
- Each statement owns its SQLite VM. A row view checks its statement's lifetime
  and generation. Extracted text and byte views borrow the current row.
- `refql::result<T>` carries either a value or an owning error. Stepping returns
  an optional row on success. Explicit cleanup reports errors. Destructors never throw.
- M3 returns owning records. Future lookup operations should distinguish a
  successful lookup with no matching row from failure. Error categories beyond
  the native driver and throwing convenience APIs remain open.

## 7. SQL generation and safety

Generate SQL from structured metadata and, later, query expressions. Quote identifiers with dialect rules and bind runtime values through placeholders. Never construct SQL by concatenating untrusted values. Raw SQL is intentionally a first-class capability, but a raw fragment is distinct from a safe structured expression.

Compile-time generation is desirable for static schemas, statements and query structures where it is useful and compiler-supported. Runtime query construction is valid for dynamic filters and variable-length inputs. Do not force compile-time SQL at the cost of brittle code.

Define SQL-specific semantics explicitly. For example, SQL NULL comparisons require `IS NULL` / `IS NOT NULL`; ordinary equality with a bound NULL does not behave like C++ optional equality. AND/OR precedence, empty `IN` lists, ordering of NULLs, and unsupported backend operators must not silently change meaning.

Start with single-table CRUD, explicit column lists, and one primary key. Composite keys, joins, projections, generated IDs, upsert behavior and returning rows can expand this model deliberately. An insert/update/delete affecting unexpected numbers of rows must be observable. Do not treat affected-row counts or generated IDs as portable without checking driver semantics.

### 7.1 Static metadata, runtime values and dynamic query structure

**Design invariant:** use compile-time information wherever it is available without restricting functionality that inherently requires runtime decisions. The following architecture is a proposed baseline; it is not a commitment to two duplicated query engines.

| Information | Availability / responsibility |
|---|---|
| Entity member identities, types, annotations and SQL names | Compile-time reflection and metadata |
| Operator and field compatibility for statically known operands | Compile-time constraints |
| SQL shape for a fully static expression | Compile-time where useful; runtime lowering also valid |
| Filter values, limits and offsets | Runtime bound parameters where the dialect permits |
| Optional predicates, runtime-length lists, grouping and sort field choices | Runtime query composition |
| Database contents, preparation and execution | Runtime |

**Static query path.** A field expression such as `refql::field<^^User::age> >= minimum_age` can have a type encoding the reflected member, operator and operand type, while storing the runtime value of `minimum_age` in its object. An expression node might be parameterized by `std::meta::info` and operand type; this does not require the operand to be constant-evaluated. Copy/move runtime values into owning storage by default, particularly strings and ranges; avoid dangling views and references after a builder is saved or moved. Use explicit borrowing only under documented lifetime contracts.

A static builder may encode clause structure in its C++ type. Different `.where()` calls may consequently return different types. Compile-time SQL generation is an opportunity, not a prerequisite: runtime SQL lowering can be a sensible first implementation even for static queries.

**Dynamic query path.** A builder with a stable C++ type should accept optional predicates in ordinary control flow. It may store a runtime expression tree, a type-erased expression representation, or a structured clause/parameter buffer. Choose the simplest representation that preserves operator precedence, validation, ownership and shared lowering. Do not erase typed checks at the call site for known reflected fields merely because the destination builder is dynamic.

```cpp
// Illustrative API; not a verified implementation.
auto q = database.dynamic_select<User>();
if (filter.minimum_age)
    q.where(refql::field<^^User::age> >= *filter.minimum_age);
if (filter.name)
    q.where(refql::field<^^User::name> == *filter.name);
q.order_by<^^User::created_at>(refql::descending);
auto result = q.execute();
```

Repeated `where` calls are proposed to combine with AND; OR and NOT require explicit expression composition, with parentheses generated as necessary. A zero-predicate query must remain valid. Runtime list sizes (e.g. `IN`) may alter placeholder counts even when field and operator are static. Define the empty-list contract, check backend limits, and keep values bound. Runtime null tests must use an appropriate SQL predicate, not ordinary equality with a bound NULL.

**Runtime field selection.** A `std::meta::info` template argument cannot come from runtime input. Instead, generate an ordinary runtime-accessible descriptor table from reflected persisted fields. Descriptors may contain stable logical IDs, SQL identifiers, value category and supported operations; do not require runtime reflection objects. Resolve runtime user choices through this table, with explicit errors for unknown names, transient members, ambiguous/out-of-scope columns, unsupported operations and incompatible values. A runtime selector must not accept an unchecked SQL expression. Column identifiers cannot be supplied as bound parameters: validate and quote the canonical identifier via the dialect. Sort direction and operators should come from constrained enums or expression nodes rather than arbitrary strings. If a selector is created from a name, specify whether it matches stable logical names or SQL names.

**Grouping and projections.** `GROUP BY` takes field/expression identities, not ordinary value parameters. A grouping field can be selected statically or at runtime; both paths must have defined result shapes. For example, a static grouping could yield an explicit projection of nullable `age` and `COUNT(*)`. A runtime grouping can vary the key's SQL/C++ type, so use either a fixed compatible projection with validation, a discriminated key/row representation, or compile-time dispatch over known alternatives. Do not assume one full `User` per group or silently rely on SQLite's permissive bare-column aggregate behavior. Validate non-aggregate projections against grouping rules for the supported subset; expose dialect-specific extensions explicitly. Handle NULL groups and aggregate result types (including count width and nullable aggregates). Grouping and aggregates are read-only query operations and do not change entity persistence metadata.

```cpp
// Possible future API, intentionally not a finalized signature.
auto group = refql::dynamic_field<User>::resolve(selected_column);
// Check resolution result; then select a compatible key and COUNT(*).
auto summary = database.dynamic_select<User>()
    .select_group_key_and_count(*group)
    .group_by(*group)
    .execute();
```

The grouping example assumes a successful validated lookup; exact error and projection APIs remain open. A runtime grouping key should have an explicit variant or otherwise documented dynamic type contract. A runtime sort field does not by itself change the result type.

**Shared infrastructure.**

```mermaid
flowchart TD
    S[Static expressions + runtime operands] --> L[Shared SQL lowering and value binding]
    D[Dynamic builder + validated runtime fields] --> L
    M[Reflected entity metadata and codecs] --> S
    M --> D
    M --> L
    L --> B[Dialect + native prepared statements]
    B --> R[Typed or explicitly dynamic result mapping]
```

A possible `.dynamic()` transition could preserve an existing static query's clauses and owned values while making subsequent runtime additions possible. This is optional; do not build it until both construction modes have a useful implementation. Shared expression vocabulary and SQL semantics are more important than identical internal representations. If SQL or statements are cached later, key them by actual statement shape and connection/backend context; changing a bound value should not invalidate shape-based caches, whereas changing an identifier or placeholder count may. Do not introduce unbounded implicit caches.

Acceptance criteria: static runtime operands, dynamic optional predicates, runtime column selection, safe parameter ownership and equivalent hand-written SQL results; grouped projections and runtime-varying key types must have explicit tested semantics before advertising their support.

## 8. Schema lifecycle

Separate schema generation from schema migration. Creating a table for a new database can be derived from entity metadata, but changing a C++ struct does not authorize destructive modification of existing data.

- Generate explicit `CREATE TABLE` and index statements for the supported model.
- Validate actual schemas as a later step; `CREATE TABLE IF NOT EXISTS` does not prove that the existing table matches the entity.
- Design migrations as explicit, versioned operations with clear failure behavior. Stable table/column overrides should support C++ renaming without changing storage names.
- Do not silently drop, recreate, or rename tables/columns. Cache consumers may deliberately choose a rebuild strategy; the library cannot assume all data is disposable.

## 9. Backend extension strategy

SQLite first. A plausible later API is `refql::database<refql::sqlite>` and `refql::database<refql::postgresql>`. Concepts may describe the minimum backend and dialect capabilities once those requirements are known. A template parameter is not a requirement for the initial RAII wrapper.

Portable concepts include entity metadata, many query expression nodes, and common value semantics. SQL syntax, type mapping, placeholder spelling, generated keys, migrations, transactions, full-text search, concurrency, error codes, connection handling and extensions differ. Keep capabilities explicit and offer backend-specific escape hatches. A future PostgreSQL spike should validate real boundaries rather than force superficial interchangeability.

## 10. Repository shape (proposed)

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
│   ├── core/
│   ├── reflection/
│   ├── mapping/
│   ├── schema/
│   ├── query/
│   ├── dialect/
│   └── backend/sqlite/
├── src/
├── tests/
├── examples/
└── benchmarks/
```

Create directories as their implementations arrive. No need for empty modules, a separate utility library, or a header-only constraint. CMake targets should expose only necessary dependencies and distinguish experimental reflection components from native wrappers where helpful. Packaging/export conventions are to be decided before external consumption.

## 11. Performance and observability

Prefer prepared statements, predictable ownership, explicit transactions for batches, and typed decoding over repeated intermediate JSON or dynamic field maps. Avoid claiming zero overhead or universal allocation-free execution. Compare reflected mapping with equivalent hand-written SQLite C API operations under the same schema and transaction conditions in later benchmarks. Include cold vs warm preparation costs and meaningful workload sizes.

Make failure context useful without logging parameter values or sensitive application data by default. The library may be used for email or other private records.
