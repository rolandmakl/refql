# refql — Architectural decisions and handoff context

This log records the outcome of an earlier ChatGPT discussion, not a verbatim transcript. It distinguishes explicit owner intent from proposed design directions and unresolved implementation choices. Do not treat illustrative code as a compiler-verified contract.

Status vocabulary:

- **Established intent:** explicitly requested or endorsed by the project owner.
- **Proposed baseline:** design suggested during discussion; use as a starting point, not an irrevocable decision.
- **Open:** requires investigation or a later design choice.
- **Superseded:** retained for history after a replacement decision is made.

## D001 — Independent reusable library

**Status:** Established intent.

**Context:** Applications need reusable database operations while retaining control over their own data models and business rules.

**Decision:** Develop refql as a standalone relational database library with a public C++ API.

**Consequences:** Keep application-specific dependencies and workflows outside the library. Verify the public interface through independent tests and standalone examples.

## D002 — Modern C++ as an explicit learning objective

**Status:** Established intent.

**Context:** The owner wants practical experience with C++20/23/26 for professional development and is willing to use experimental toolchains for a personal project. Prior work includes C++17 template-heavy serialization and embedded libraries.

**Decision:** Treat modern language exploration as an important project objective alongside usefulness. Use C++26 static reflection to investigate automatic relational mapping.

**Consequences:** An older-standard implementation or third-party ORM might deliver functionality sooner but would bypass the intended learning exercise. Experimental support must be verified; do not use macro registration as a silent substitute. Older C++ compatibility is not a goal at present.

## D003 — SQLite first, other engines possible

**Status:** SQLite first. D023 defines the backend boundary adopted in M5. D037 records its validation with PostgreSQL.

**Decision:** Implement only SQLite initially. Distinguish reflection/relational metadata, mapping, backend operations and native driver responsibilities. Consider PostgreSQL later as a practical test of these boundaries.

**Alternatives considered:** SQLite-only ORM (simplest immediate implementation); a fully generic SQL engine abstraction from day one (broader but speculative).

**Rationale:** Keep the initial scope practical while avoiding unnecessary coupling. Other engines differ in types, SQL syntax, locking, error behavior, connection handling and extensions; a universal lowest-common-denominator interface is not desired.

## D004 — Three complementary abstraction levels

**Status:** Proposed baseline.

**Decision:** Offer raw SQL and RAII resources, reflection-based object mapping, and optional typed SQL expression construction. Do not force consumers into the highest abstraction layer.

**Rationale:** Routine CRUD should require little boilerplate, but advanced queries and database-specific capabilities must remain accessible. The typed DSL is a valuable independent learning opportunity, not a requirement for using the library.

**Consequences:** Design and test the lower layers before the upper layers. Typed SQL must have explicit execution and bound runtime values. Avoid hiding database behavior behind ordinary member access.

## D005 — Static metadata, ordinary C++ entities

**Status:** Proposed baseline.

**Decision:** Use compile-time member inspection and reflection-visible annotations for relational metadata; avoid mandatory base classes, registration macros, and runtime reflection registries. Start with simple accessible named fields and add more complex object shapes only as needed.

**Rationale:** This is the project's central exploration of C++26. Reflection discovers metadata at compile time; runtime objects still use conventional C++ storage and driver calls.

**Consequences:** The pinned compiler must support the specific reflection operations used. Annotation vocabulary, exact syntax, supported type categories, diagnostics, and storage of compile-time metadata must be tested before being finalized.

## D006 — Codecs separate from reflection

**Status:** Proposed baseline.

**Decision:** Use typed, extensible codecs for C++ to database representations. Reflection enumerates members and associates them with codecs rather than trying to infer every conversion from a member name or type.

**Rationale:** Value conversion is useful without reflection and can be tested independently. Custom domain types should have explicit conversion contracts. SQLite's dynamic typing makes strict NULL/range/type handling important.

**Open details:** Codec concept and customization mechanism, backend-specific representation, conversion policies, default chrono/enum representation and text/blob lifetimes.

## D007 — Explicit resource and execution semantics

**Status:** Proposed baseline.

**Decision:** Use RAII for native resources, explicit transaction boundaries and execution. Prefer compile-time backend selection when static, with runtime polymorphism only if actually needed.

**Rationale:** A C++ library should make ownership, failure, cost and lifetime understandable. Do not hide I/O in entity access, automatically load relationships, or introduce a global identity map. Use standard-library features where they fit rather than reproducing every embedded restriction.

**Open details:** Error model (`std::expected` candidate), optional throwing APIs, connection/statement lifetime enforcement, row cursor design, threading and cancellation.

## D008 — Schema generation is not migration

**Status:** Refined by [D036](DECISIONS.md#d036--schema-inspection-and-application-owned-migrations).

**Decision:** Generate supported SQL schema declarations from metadata, but never silently mutate existing tables to match a changed C++ type. Support stable SQL names and explicit schema validation. Applications own versioning and migrations.

**Rationale:** C++ entities and physical databases evolve independently. Applications may store anything from disposable caches to irreplaceable business records. The library cannot assume all data can be regenerated.

**Consequences:** Destructive migrations and cache rebuilds require explicit application policy. Even `CREATE TABLE IF NOT EXISTS` does not validate schema compatibility.

## D009 — Reproducible experimental toolchain

**Status:** Established willingness to use experimental compilers; specific toolchain is a proposed baseline.

**Decision:** Investigate a GCC 16-series compiler and its C++26 reflection support using a Docker-based CMake environment suitable for WSL. Verify actual capabilities before pinning compiler version and flags. A compatible alternative experimental compiler is acceptable if needed.

**Rationale:** Reproducibility and feature probes are more reliable than assumptions about standard-mode support. The earlier discussion mentioned GCC 16.2 and `-std=c++26 -freflection`; these are candidates, not verified build results.

**Consequences:** M0 records actual feature support for reflection, expansion statements and annotations. If support is missing, report and reconsider the relevant milestone rather than silently reverting to C++17 workarounds.

## D010 — No blanket header-only requirement

**Status:** Proposed baseline.

**Decision:** Compile-time machinery naturally lives in templates/headers or eventually modules. Non-template driver wrappers may use compiled implementation files. CMake targets should reflect actual dependency boundaries.

**Rationale:** Header-only delivery is not inherently advantageous for every component. Keep compile times, dependency exposure and usability in view.

## D011 — Project identity: refql

**Status:** Established intent (owner selected `refql`).

**Decision:** Use `refql` as the project name and public C++ namespace; public headers use `include/refql/`. The name evokes reflection and querying without tying the project permanently to one C++ standard or database engine.

**Consequences:** Replace the provisional `db` namespace in documentation and future examples. D074 and D076 later settled package naming and licensing. No name-availability or trademark checks have been performed.

## D012 — Runtime operands and runtime query construction

**Status:** Established requirement for runtime flexibility. D025 and D026 implement both SELECT builders. D013 tracks grouping.

**Context:** The owner specifically asked whether reflected `where` and `group_by` APIs support runtime values. The library must be usable by applications whose filters and grouping selections are not known until execution.

**Decision:** Separate static field/type metadata, runtime operands, and runtime query shape. Typed expressions must accept ordinary runtime values and bind them safely. Support optional predicates and validated runtime field selection (including ordering and grouping). Static reflection is an enabling technology, not a requirement that every query be constant-evaluated.

**Proposed implementation:** A typed expression path and a stable-type dynamic builder share relational metadata, field/operator semantics, codecs and backend execution as described in D023. Static nodes can encode member identity/operator in their type and own runtime values in their object. Dynamic nodes may use type erasure, a structured AST or another justified representation; a `.dynamic()` conversion is optional. Runtime field choices resolve against generated ordinary descriptors, not runtime `std::meta::info` template arguments.

**Alternatives considered:** Compile-time-only query builder (rejects ordinary runtime composition); raw SQL as the sole runtime escape hatch (inadequate for the intended typed query layer, although raw SQL remains supported); independent duplicated static/dynamic query engines (unnecessary unless evidence justifies divergence).

**Consequences:** M6 is split into typed runtime operands and dynamic composition. Values are bound; identifiers are validated and quoted, never bound as values. Preserve compile-time validation wherever field and operand types are known; use runtime validation otherwise. Own operands by default and define deterministic parameter order and SQL-specific semantics. Compile-time SQL generation is optional rather than an absolute requirement.

## D013 — Grouping and runtime-dependent result shapes

**Status:** Implemented in D033 through D035 for typed and runtime grouping.

**Decision:** Support `GROUP BY` over compile-time fields and validated runtime-selected fields, with explicit grouping keys and aggregates/projections. A runtime grouping field may change the result key type; a stable typed projection is only valid if compatible with the selected field. Otherwise use an explicit variant/dynamic row or compile-time dispatch over known alternatives.

**Rationale:** SQL grouping changes the meaning and often the shape of the result. Binding a column name as a value does not select that column, and selecting full entities without valid grouped projections can produce misleading or backend-dependent results.

**Consequences:** D034 establishes the typed projection and HAVING rules. D035 uses an owning dynamic row for runtime-selected keys. Test static and dynamic equivalents, NULL groups, differing key types, aggregate result types, identifier rejection and invalid projections.

## D014 — M0 toolchain verified (2026-12-14)

**Status:** Accepted. Resolves the compiler choice in D009.

Use the Dockerfile's digest-pinned official GCC 16.2.0 image with CMake, Ninja
and CTest. The [M0 probes](DEVELOPMENT.md#verified-toolchain-probes) passed with
`-std=c++26` and target-specific `-freflection`, including annotation extraction.
This covers our immediate needs without a development compiler or changes to
the host toolchain. Run the probes again before changing the compiler pin.
The initial disposable build directory was superseded by D015.

## D015 — Persistent container builds for VS Code and the terminal (2026-12-14)

**Status:** Superseded by D016.

Use the same [Dockerfile](../Dockerfile) and [CMake presets](../CMakePresets.json)
in the former VS Code Dev Container and the
[host helper](../dev). CMake, Ninja, GCC, CTest and GDB run together so compiler
discovery, runtime libraries and debugger source paths agree. The project still
uses standard CMake commands without depending on Docker for each compiler call.

Mount the checkout at `/src` in both environments. Keep Debug and Release in
separate Git-ignored build trees owned by the developer. This preserves incremental
builds across container restarts. The cache uses absolute container paths, so
native builds require a separate tree. See the [workflow](../README.md#building-and-testing).

## D016 — VS Code in WSL with Docker tasks (2026-12-14)

**Status:** Accepted. Supersedes D015.

WSL CMake Tools and the Dev Container configured the same build directory
using different absolute paths. The WSL compiler then rejected the C++26 flags.
Run the [VS Code tasks](../.vscode/tasks.json) through [dev](../dev) from
Linux or WSL. Disable automatic host configuration and keep the editor outside
Docker. Use the C++ debug adapter's pipe transport for GDB in Docker.

The helper mounts the project at its host path for diagnostics and breakpoints
and sets `REFQL_BUILD_PREFIX` to isolate the Docker cache from native presets.
The first build copies libstdc++ headers for editor navigation. Compiler checks
still run inside the pinned GCC image. See the [workflow](../README.md#building-and-testing).

## D017 — Native SQLite resource ownership and results (2026-12-14)

**Status:** Accepted for M1. Implements D007 for SQLite.

The compiled C++23 target `refql::sqlite` links the SQLite C library discovered by
CMake. The Docker image uses Debian's SQLite development package. The driver
has no dependency on reflection, which remains a requirement for automatic mapping.

Move-only connections and statements plus a move-constructible transaction guard
retain shared connection state. Borrowing the public connection object would
couple validity to its address and lifetime. Instead, explicit close reports
busy when dependents exist and destruction releases the last owner's native state.
Transaction move assignment is deleted because replacing a live guard could
discard a rollback failure. Both protector macros in
[`refql.hpp`](../include/refql/refql.hpp) take the class name to spell
the deleted constructor and assignment operator. Internal native owners use both.

A row holds a weak reference to statement state and a generation number.
This costs one control block per statement and a weak lock per checked access,
but detects stale rows without extending resource lifetimes. Extracted string
and byte views remain borrowed. Bindings copy runtime data by default.

Use `std::expected` for recoverable failures and an optional row for successful
iteration. This separates failure from exhaustion and allows named operations
to report cleanup failures that destructors cannot return. Primitive reads check
storage classes before SQLite can coerce them. General conversions belong to M2.

See the [driver contracts](SQLITE.md), [implementation](../src/sqlite/) and
[integration tests](../tests/sqlite/).

## D018 — Checked, owning SQLite codecs (2026-12-14)

**Status:** Accepted for M2. Resolves D006 for the SQLite backend.

Specialize `refql::sqlite::codec<T>` and use the constrained free functions
`bind_value` and `read_value<T>`. Keep the customization point backend-specific
while only SQLite is implemented. Storage classes and integer limits are
SQLite contracts. This lets the codec reuse prepared statements and checked
row access directly, without a common intermediate variant or entity metadata.
The M1 primitive API remains available for explicitly borrowed reads.

The C++20 `codable` concept checks the interface. Runtime checks enforce range,
exact float conversion, finite values, 0/1 booleans and non-NULL storage types.
Strict narrowing can reject a decimal stored as double when read as float.
Choose double for those values. String and BLOB reads own their data, at the
cost of copying it while the row is valid. Only one optional layer is supported
because SQL NULL cannot distinguish nested missing values. Use explicit
representations for domain types to keep storage stable across source edits.

Codec validation reports `SQLITE_MISMATCH` with operation `codec`. M1 errors
retain their original diagnostics. See the [contract](CODECS.md),
[boundary tests](../tests/sqlite/codec.cpp) and
[custom enum example](../tests/sqlite/custom_codec.cpp).

## D019 — Reflected record mapping (2026-12-14)

**Status:** Accepted for M3. Implements the simple record subset of D005.

Keep the [descriptor and visitor](../include/refql/reflection/record.hpp)
independent of SQLite. The C++26 target holds a static member sequence because
GCC 16.2 needs a stable address for expansion. Names are ordinary string views.
The [SQLite mapper](../include/refql/sqlite/mapping.hpp) combines reflected field
types with D018 codecs, leaving the low-level driver usable in C++23.

For hand-written SQL, use one anonymous parameter per member in declaration
order. Reject named and numbered slots because repeated names and sparse slot
numbers can break a one-to-one mapping. Matching result columns by exact name
allows reordered projections and avoids silently swapping fields of the same
type. Require a complete projection, with aliases for different SQL names.
A missing column and an SQL NULL have different meanings.

For small records the mapper checks names per row with a fixed-size index array.
This incurs quadratic worst-case name comparisons and avoids cache invalidation
across statements. Default construction followed by assignment keeps the first
implementation simple and excludes immutable or non-default-constructible types.
See the [contract](MAPPING.md) and [tests](../tests/mapping/).

## D020 — Persisted fields and SQLite schema creation (2026-12-15)

**Status:** Accepted for M4. Extends D005, D008 and D019.

Keep `record_descriptor` as a view of the C++ record. Derive a separate
`entity_descriptor` from typed annotations using C++26 reflection. M3's
binding and name-based decoding now consume the same persisted fields as
schema generation. Filtering transient fields before codec checks permits
non-persistable cache types. Name overrides affect reads as well as DDL.
Keep logical constraints in the descriptor and SQLite spelling, identifier
quoting and ASCII case-insensitive duplicate checks in the SQLite layer.

Derive nullability from optionality. Reject incompatible annotations rather
than allowing the C++ and database contracts to diverge. Permit at most one
caller-supplied primary key. Use `INT NOT NULL PRIMARY KEY` for integer keys
to prevent SQLite from assigning a rowid when the caller provides NULL.
Generated keys and AUTOINCREMENT need an explicit policy in a later milestone.

Generate an ordered list of statements without I/O. Execute only on an
explicit creation call. Existing tables cause an error because silently
accepting them would imply schema compatibility without checking it. Index
creation may fail after the table is created, so the caller can wrap the
operation in a transaction for atomicity. The library never drops a table
to recover. See the [contract](SCHEMA.md), [introspection and rollback
tests](../tests/schema/schema.cpp) and [diagnostic cases](../tests/schema/invalid.cpp).

## D021 — Single-column foreign keys (2026-12-15)

Accepted for M4.1. Use a reflected target member in `foreign_key` to resolve
persisted names, check primary or unique eligibility, and compare the C++
types after unwrapping optionality. This preserves renames and catches invalid
references during compilation. Inspect the target member directly to allow
self-references. The runtime descriptor keeps the resolved names and actions.

Enable and verify foreign-key enforcement on every SQLite connection so the
same constraint applies to generated and raw SQL. This can cause writes that
previously succeeded against an existing database to fail. Default both
actions to NO ACTION and require explicit opt-in for cascading changes.
Keep index creation, parent creation and joins separate. See the [foreign-key
contract](SCHEMA.md#foreign-keys) and [tests](../tests/schema/foreign_key.cpp).

## D022 — Read-only schema validation (2026-12-15)

Accepted for M4.2. Compare the entity and its SQLite codec declarations to
one live table on explicit request. Return an owning report so callers can
inspect several differences together. A missing table is a difference. A
failed inspection is an operation error. Keep migration policy with the caller.

Exact mode compares supported structure, ignoring order and index names.
Compatible mode permits extra nullable columns, extra simple non-unique
indexes and matching affinity on non-key columns. Keep primary-key spelling
strict in both modes to protect the D020 rowid policy. Full DDL equivalence
and data integrity checks exceed what the selected SQLite metadata describes.

Compile the common inspector once in `refql::sqlite_mapping`. It reuses M3
decoding while leaving the driver independent of reflection. See the
[scope and comparison rules](VALIDATION.md) and [tests](../tests/schema/validation.cpp).

## D023 — Compiled backend operations through ADL (2026-12-15)

Accepted for M5. Refines D003, D005, D007 and D010. Keep reflection and
public CRUD templates in common headers. Resolve ordinary execution
overloads in the connection's namespace through argument-dependent lookup.
Each backend owns its operation implementation. The common API imposes no
query language, statement class or virtual connection hierarchy.

The application instantiates field access for its own types. Requests borrow
typed callbacks that hide the entity type from the backend. This preserves
the C++23 driver, native statements and checked codecs. It costs an indirect
call per callback and requires synchronous execution. The connection's
static type determines the backend. Runtime plugin loading is outside this
contract. The [in-memory test](../tests/crud/dispatch.cpp) checks that the
generic headers and callbacks work without SQLite. See [backend boundaries](BACKENDS.md).

## D024 — Key policy and CRUD results (2026-12-15)

Accepted for M5. Extends D020 and D022. Keep caller-supplied keys by
default. Opt in with `primary_key{.generated = true}` on `std::int64_t` to
cover the entire SQLite rowid range. Schema generation and validation share
that policy. Omit the generated key from inserts even if its member has a
value. Use SQLite's ordinary rowid allocation without AUTOINCREMENT.

Return the typed key for either policy using RETURNING, and finish the
statement before reporting success. Leave the input object unchanged
because a later rollback can invalidate the key. A missing row is a
successful empty optional from find. Report direct affected counts for
update and erase so missing and unexpectedly broad matches remain visible.
List materializes complete owning records. Partial updates, query filters
and streaming need separate contracts. See the [API](CRUD.md), [standalone
consumer](../examples/basic/) and [integration tests](../tests/crud/).

## D025 — Typed SELECT and a shared postfix description (2026-12-15)

Accepted for M6a. Implements the static path of D012 and extends D023.

Build a connection-independent query from reflected fields, typed expression
templates and owning operands. A field identifies a persisted column by
index within one entity. Reject foreign owners and incompatible operand
types during compilation. Copy text views into owned strings for string
columns. Repeated filters combine with AND, ordering terms append, and the
last limit and offset win. NULL tests consume no parameters.

Keep the query shape in static storage as postfix nodes, sort terms and
paging flags. This preserves grouping without exposing expression template
types in the compiled library. M6b can supply the same spans from runtime
storage. The backend interprets the description at execution. SQLite uses
a stack of SQL fragments and prepares a fresh statement, incurring runtime
string allocation. No statement cache or connection is retained by a query.

Bind values in left-to-right predicate order followed by limit and offset.
Reject negative or overflowing counts before dispatch. Decode complete
records eagerly, including keyless records. See the [query contract](QUERY.md)
and [SQLite reference comparisons](../tests/query/execution.cpp).

## D026 — Dynamic SELECT and validated field selection (2026-12-15)

Accepted for M6b. Implements the dynamic path of D012 and extends D025.

Optional filters need a builder whose type stays fixed during ordinary
control flow. Use `dynamic_select<T>()` or convert a typed query with
`.dynamic()`. A named builder mutates in place. A typed predicate becomes
a `dynamic_predicate<T>` after checking its owner and operands. Passing a
dynamic predicate to a typed query's `where` also makes the result dynamic.

Store owned postfix nodes, sort terms and operands. This reuses the M6a
request and compiled backend without introducing a second expression tree
or per-node virtual calls. Reflection generates a variant with one
alternative per persisted column. Its index preserves field identity across
repeated types. Runtime storage costs include vector allocations and space
for the largest alternative per operand. A dynamic writer must compile
for every persisted value type and paging.

Resolve exact persisted names through `dynamic_field<T>` and reuse typed
operators for the selected member. This keeps aliases unambiguous and
makes incompatible selections explicit errors before execution. Variable
length `in` uses one bound slot per element. Empty membership is false
for all rows. Reject optional elements to avoid accidental UNKNOWN results
from NULL list entries. SQLite reports excess parameters so callers can
choose how to handle large inputs without silently changing query semantics.

See the [contract](DYNAMIC.md), [SQLite tests](../tests/query/dynamic.cpp)
and [backend dispatch tests](../tests/query/dispatch.cpp).

## D027 — Typed projections for eager SELECT (2026-12-15)

Accepted for M7a. Extends D025 and D026 while preserving D019 and D023.

Call `project` last on either builder. The result owns the base query so
several projections can reuse its filters without changing their meaning.
One selected member yields its own declared type. Multiple members yield
a tuple in argument order. Named output records match by exact persisted
name and type, including optionality. Reject duplicate and ambiguous
selections. A full record remains the default.

A partial source entity would conflate an omitted column with a default
value or SQL NULL. Instead, a named projection defines a complete, smaller
record. The existing name-based mapper handles it. Scalar and tuple
projections use checked positional reads because the backend receives
an explicit ordered list. The source descriptor stays intact for clauses
that refer to unselected fields.

Store the selection in static metadata and pass a span through the existing
synchronous ADL request. This changes the layout of `select_description`
and requires rebuilding compiled backends. The driver still compiles as
C++23 without application types or reflection. Execution remains eager.
See the [contract](PROJECTIONS.md), [SQLite tests](../tests/query/projection.cpp)
and [non-SQL dispatch test](../tests/query/dispatch.cpp).

## D028 — Runtime-selected projections and owning rows (2026-12-15)

Accepted for M7b. Extends D026 and D027.

Return a checked projected query when the caller provides resolved fields
or a range of them. Preserve the requested order and reject duplicate and
empty selections. An empty span already means a complete entity in D027.
Keep that meaning exclusive to queries without an explicit projection.

Reuse the synchronous SELECT request. The query owns the indexes and
lends them during execution. Generate one checked decoder per persisted
member so each result position can be read using its source codec. The
backend API and parameter numbering stay unchanged.

Use one owning variant per selected value. Unlike predicate operands,
output values preserve optional wrappers. Field indexes distinguish
repeated types. This keeps the same row type for any selection width and
avoids constructing a partial entity. The costs are one vector per row,
storage for the largest variant alternative per value and a linear search
for checked `get` access. A read-only `values()` span permits inspection
without copying. A missing field is a lookup error and a selected NULL is
a successful empty optional.

See the [contract](DYNAMIC_PROJECTIONS.md), [SQLite tests](../tests/query/dynamic_projection.cpp)
and [backend dispatch test](../tests/query/dispatch.cpp).

## D029 — Lazy SELECT through an owning cursor

Accepted for M7c. Extends D017, D023, D027 and D028.

The M6 request borrows callbacks from the caller. A cursor can outlive
that stack frame. Add a synchronous ADL `open_select` operation that takes
only the metadata, query description and writer. Bind during opening.
Keep eager dispatch independent so backends can offer either capability.
SQLite shares preparation and binding and returns its RAII statement.
The common result set owns this cursor and a copy of the projection decoder.

Use `result<std::optional<Row>>` for `next()` so a backend error, exhaustion
and a row containing SQL NULL remain distinguishable. Release the cursor
at exhaustion or on failure. Prefer the original step or decoding error
when cleanup also fails. An explicit `close()` reports cleanup failures.
Early loop exit allows continuation. Destruction relies on cursor RAII.

Expose a single-pass C++20 input range with one cached `result<Row>`.
The iterator reports a late failure once. The result set invalidates
iterator copies when the cursor advances. The [generator probe](../tests/cpp/generator.cpp)
verified coroutine suspension, input iteration and early exit in the
pinned toolchain. Sharing the explicit cursor with a small iterator keeps
checked cleanup and explicit stepping available without another coroutine
frame. The library has no generator dependency.

See the [streaming contract](STREAMING.md), [SQLite tests](../tests/query/streaming.cpp)
and [independent backend tests](../tests/query/streaming_dispatch.cpp).

## D030 — Relationship descriptors and qualified query sources

Accepted for M8a.1. Extends D021, D023 and D025 through D029.

An entity type alone cannot distinguish two occurrences of the same
table in a self-join. Identify each occurrence with `source<T, Role>` and
let the query scope resolve those identities at compile time. An
unqualified field requires exactly one occurrence of its entity. This
preserves existing single-source calls and catches ambiguous references
before execution. Backend authors choose their own aliases. Using
runtime strings for role identity would defer these checks until execution.

`relationship<Member>` reuses the foreign-key annotation and validated
schema metadata to expose both reflected endpoints and persisted indexes.
Describing a relationship performs no I/O. M8a.1 supports multiple roles in
compile-time scopes and executes one source. Explicit joins follow in M8a.2.

Predicates, ordering and projections share a `column_ref` with zero-based
source and field indexes. The eager and streaming ADL operations borrow a
span of source descriptions during dispatch. Compiled backends must rebuild
and read table metadata from the SELECT description. CRUD is unchanged.

See the [source contract](SOURCES.md), [backend migration](BACKENDS.md#request-contract),
[scope and SQLite tests](../tests/query/sources.cpp) and
[negative compilation cases](../tests/query/invalid.cpp).

## D031 — Inline source roles and foreign-key joins

Accepted for M8a.2. Extends D021, D025, D027, D029 and D030.

Use `tag<>` for local source roles. A captureless lambda as the default
template argument gives separate occurrences distinct types on GCC 16.2.
Keep the token or alias the tag once for reuse. Explicit named roles
remain available for stable shared interfaces.

Each typed join introduces one source. The chosen foreign-key member
determines the referenced key. This avoids guessing between multiple
relationships to the same table. Resolve the member in the extended scope
to support both directions. Reverse traversal can name an existing parent
when several roles match. Self-joins require a qualified member. Reject
duplicate sources, out-of-scope roles and ambiguous endpoints.

A Boolean expression may now span several sources. Validate every leaf
against the receiving scope at compile time. A qualified NULL test can
refer to a normally required field on the nullable side of a LEFT JOIN.
Apply this nullability during positional decoding, leaving the persisted
record and its codecs unchanged. An optional stays a single optional.
An explicit scalar or tuple projection determines the result shape.
This avoids guessing which entity a joined row should represent.

Pass ordered join kinds and endpoint coordinates through the existing
ADL requests. Compiled backends must rebuild after the layout change.
SQLite generates internal aliases and validates the endpoint metadata
before preparation. Join construction performs no I/O. M8a.3 covers
named joined projections and runtime composition.

See the [join contract](JOINS.md), [backend changes](BACKENDS.md#request-contract),
[SQLite comparisons](../tests/query/joins.cpp) and
[negative compilation cases](../tests/query/invalid.cpp).

## D032 — Joined output assignments and runtime field selection

Accepted for M8a.3. Extends D026 through D031.

A self-join can expose several columns with the same persisted name.
Mapping them to a report by name alone is ambiguous. Use
`project<R>(into<^^R::member>(field), ...)` to specify the assignments.
Validate all persisted output members exactly once and check their types
against the source occurrence, including LEFT JOIN nullability. Decode
by position and assign through reflected member splices. This keeps
backend SQL independent of output names. Output records must be
default-initializable with assignable mapped members.

Build the joins before conversion to a dynamic query. Its type retains
the ordered source scope and join terms. Field selectors may resolve
a source token, a checked runtime source index or an unambiguous persisted
name. Distinct scopes cannot exchange joined selectors. A runtime change
to the join list could change the result type and invalidate selectors,
so this milestone supports runtime clauses within a fixed join list.

Keep the single-source operand representation. For joined filters, an
outer variant selects the source's operand variant. Binding visits only
the held values in predicate order. Runtime result variants use one
alternative per persisted column in source order. This distinguishes
aliases even with repeated member types and preserves one optional layer.
The costs include generating alternatives for every in-scope column and
storing the largest alternative per value. The SELECT request layout and
ADL operations from D031 remain unchanged.

See [the contract](JOINED_QUERIES.md), [SQLite comparisons](../tests/query/joined_queries.cpp),
[compile-time checks](../tests/query/invalid.cpp) and [backend dispatch](../tests/query/dispatch.cpp).

## D033 — Typed ungrouped aggregates

Accepted for M8b.1. Extends D013, D027, D029 and D032.

Use `project` for aggregate expressions on both query builders. Keep
the operand field statically identified while allowing dynamic predicates
and joins with a known scope. Accept only aggregate terms in a summary.
Reject duplicates and bare source-field ordering. The existing scalar,
tuple and explicitly mapped record decoders share checked positional
reads. Standard output paging can suppress the one summary row.

Distinguish `count()` from `count(field)` so callers can count unmatched
left-join rows or count a required child key. Use signed 64-bit results
for both counts. Extrema preserve the underlying type, sums widen to
signed 64-bit or double and averages use double. A single optional layer
represents empty or all-NULL input for each value aggregate. Returning
zero for empty sums would lose the distinction from a measured zero.

Extend `projection_term` with the aggregate operation and input domain.
Compiled backends must rebuild. SQLite uses native aggregates with a
connection-local check in FILTER for each value-consuming operation.
Checking only the result would miss SQLite's conversion of text to zero
in averages and invalid values hidden by an extremum. This costs a
function call per input but retains the original column's collation,
uses one prepared statement and leaves runtime binding order unchanged.
Native integer overflow and non-finite numeric results propagate as errors.

See the [contract](AGGREGATES.md), [SQLite tests](../tests/query/aggregates.cpp),
[compile-time checks](../tests/query/invalid.cpp) and
[backend changes](BACKENDS.md#aggregate-projections).

## D034 — Typed grouping and HAVING

Accepted for M8b.2. Extends D013, D025, D026, D032 and D033.

A group can contain several distinct entities. Reading an arbitrary one
can yield misleading results even when a backend accepts the query.
Require an explicit projection of keys or aggregates. Restrict bare
fields in the projection, HAVING and ordering to the resolved grouping
keys. Do not infer functional dependencies from a primary key. This
keeps the rule predictable across tables and repeated source roles.

Use a separate builder after `group_by`. It owns the completed input
query and carries the keys in its scope. This lets constraints check
individual predicate leaves, including under OR and NOT, without
restricting the input filters. Aggregates may consume other fields.
Both typed and dynamic inputs support this transition. Existing dynamic
ordering needs a runtime membership check before dispatch.

Give HAVING its own postfix sequence. Keep one binding sequence across
WHERE, HAVING and paging. The builder computes HAVING slots using actual
input operand counts because a runtime list can change their positions.
The compiled backend receives structured keys, predicates and sort
terms through the existing ADL operations. Rebuild compiled backends
for the changed description layout.

See the [contract](GROUPING.md), [SQLite tests](../tests/query/grouping.cpp),
[compile-time checks](../tests/query/invalid.cpp) and
[backend changes](BACKENDS.md#grouping-and-having).

## D035 — Runtime grouping keys and typed aggregates

Accepted for M8b.3. Extends D013, D034 and the runtime projection rules.

A field chosen at runtime can change the key type, the number of columns
in the result and the effective nullability of a joined field. Use the
existing checked selectors and owning `dynamic_row` to represent the keys.
A variant indexed by source and field retains identity when two keys
share a C++ type or refer to different occurrences of the same table.

An all-runtime key list produces a checked builder. Reject empty and
duplicate lists at construction. Require an explicit selection. The
`refql::group_keys` marker selects all keys in grouping order as one row.
Typed aggregates after it become subsequent tuple elements. This keeps
the aggregate types and output positions predictable for any key count.
Typed positional and named projections are also available when the
caller knows the expected fields. The common layer verifies membership
of every bare field before dispatch, including nested HAVING leaves and
inherited ordering. Source scope and typed operands retain their
compile-time checks.

Runtime HAVING predicates keep their owned operands. Append their nodes
with adjusted slots and combine repeated conditions with AND. The same
ADL requests cover typed and runtime groups in both execution modes.
A left join contributes a row even for an unmatched parent. Counting a
required child field produces zero for that parent.

See the [example and contract](DYNAMIC_GROUPING.md), [SQLite comparisons](../tests/query/dynamic_grouping.cpp),
[negative compilation cases](../tests/query/invalid.cpp) and
[backend dispatch test](../tests/query/dispatch.cpp).

## D036 — Schema inspection and application-owned migrations

Accepted for the revised M9. Refines D008 and extends D022 and D023.

The application knows whether stored data is durable or disposable, how
to transform old values and when to change its version. A library migration
runner would impose a history format and sequencing policy while leaving
those decisions and the transformation code with the caller. Keep versions,
migration plans, upgrade SQL and rebuild decisions in application code.
The [catalog example](../examples/maintenance/catalog.hpp) demonstrates both
an explicit upgrade and a separate cache rebuild.

Compose the existing validation operation for a nonempty pack of reflected
records. A caller gets all requested table reports in order, including
drift. A backend failure stops inspection and propagates the original error.
The application can start a transaction for a consistent view. No new
ADL operation, schema registry or implicit transaction is required.

The SQLite driver exposes deferred, immediate and exclusive starts on the
existing transaction guard. Retain the no-argument deferred overload.
Stored foreign-key checks can scan many rows, so expose them explicitly
and independently of table validation or opening a connection. Owning
results preserve the child, nullable rowid, parent and constraint ID even
after closing the connection.

See the [contract](MAINTENANCE.md), [dispatch test](../tests/schema/dispatch.cpp),
[locking tests](../tests/sqlite/transaction.cpp), [integrity tests](../tests/sqlite/integrity.cpp)
and [rollback and persistence tests](../tests/schema/maintenance.cpp).

## D037 — PostgreSQL 17 through the existing ADL contracts

Accepted for M10. Extends D003, D023 and D036.

The [optional PostgreSQL backend](POSTGRES.md) targets the mature 17
major series. The disposable test server uses 17.12 pinned by digest.
Use libpq directly for parameter binding, protocol handling and result
ownership. Debian supplies the client library in a separate developer
image. Keep SQLite as the native CMake default and allow either driver to build alone.
D075 covers explicit backend selection in Docker.
The minor server pin makes tests reproducible and requires deliberate
updates when adopting maintenance fixes.

Common operations still dispatch by connection type. A PostgreSQL writer
owns typed binary parameters independently of any prepared statement.
Separate compiled overloads use those parameters for buffered or single-row
execution. Reflection and query descriptions remain free of engine types.
Private [SQL helpers](../src/sql/) share validation and syntax between the
two SQL implementations. The memory and range test backends retain their
existing operations without a SQL interface or virtual driver base.

Generated PostgreSQL statements target the public schema so inspection
and execution refer to the same objects even with temporary tables.
BY DEFAULT identities allow deliberate imports with explicit values.
Inserts use RETURNING and omit generated members. Binary decoding requires
matching physical types even in compatible validation. Migrations remain
application-owned.

A trailing SQLSTATE string preserves native diagnostics and requires
rebuilding consumers. PostgreSQL streams reserve the connection and drain
on close. This keeps memory bounded by the current result and libpq
buffers at the cost of potentially blocking early termination. Reusable
statements and guards can defer destruction work until the stream ends.
See the [shared contracts](../tests/shared/), [two-driver test](../tests/postgres/both.cpp)
and [stream lifetime tests](../tests/postgres/streaming.cpp).

## D038 — Reproducible performance measurements

Accepted for M11a. Keep the [benchmark suite](../benchmarks/) optional.
The dedicated tools image compiles Google Benchmark 1.9.1 in Release
mode. A development package trial reported a debug framework even with a
Release workload, so the report generator checks the recorded build type.

Compare native, driver, mapping and high-level operations within one engine
using the same fixture and transaction boundaries. Separate one-shot calls
from prepared statement reuse. A comparison that gave only the native path
a reusable statement would mix preparation and mapping costs. Measure query
construction separately from database calls. Use separate processes for peak
memory and prebuild the library for serial consumer compile probes.

Record the environment and raw samples in ignored build trees. Publish
reviewed [measurements and limitations](BENCHMARKS.md). Three repetitions
on a shared development machine can show large variation. This evidence
supports profiling decisions, with no automatic regression gate, cache
policy or general performance guarantee.

## D039 — Source examples and reference documentation

Accepted for M11b. The [API guide](API.md), [feature matrix](FEATURES.md)
and [executable examples](../examples/README.md) are the user entry points.
Keep historical decisions and milestone tracking in their own documents.
The common example sources compile independently against each backend.
Driver-specific code illustrates the differences in raw execution and codecs.
A separate application links both backends and executes the same query.

Examples use CTest for checked output and an explicit rollback boundary
for shared fixtures. Keep the existing basic and maintenance tests enabled
in the SQLite suite. Optional Doxygen output supplements the Markdown guides.
Experimental C++26 constructs may not parse fully in documentation tools.
The compiled examples verify the interfaces in use. These are source builds.
Package installation and independent consumer validation remain deferred.

## D040 — Bounded execution state and explicit prepared CRUD

Accepted for O1–O7. Extends D023, D024, D029 and D038.

Names, positions and result sizes belong to one execution. A backend
that guarantees a stable layout can opt in to a record decoder that
resolves names on its first row. The next execution starts fresh, even
on the same prepared handle. Buffered results can announce their size
before the first callback. Stepping drivers never query for a count or
reserve from an unbounded page limit. Row views use a weak lifetime
token and a borrowed address under the existing serialization rules.
SQLite generations and per-value checks remain necessary.

The compiled backends share an iterative postfix renderer. Explicit
subtree boundaries trade linear scratch storage for linear rendering
work on deeply chained queries. Query operands remain owning. Disposable
vectors and arrays can transfer their elements, and a projected rvalue
query can transfer its selection into a stream. Dynamic rows expose
separate copying, borrowing and consuming accessors.

Preparation is explicit because statement lifetimes pin resources and
PostgreSQL may require additional round trips. The common type enforces
the entity and operation, and ADL selects the native preparation and
execution overloads. Each execution borrows fresh callbacks. The
application controls transactions and recovery. No automatic statement
cache or implicit retry is added. Rebuild consumers with the updated
request and row layouts.

See [measurements and remaining options](OPTIMIZATIONS.md). The checked
application comparison includes runtime construction and decoding on
both paths. Keep the simpler positional baseline for a separate measure
of the cost relative to prewritten SQL.

## D041 — PostgreSQL key ordering and checked binary reads

Accepted for P1 and P2. See the [measurements](POSTGRES_MATERIALIZATION.md).

Explicit NULL placement can force a sort even when a primary key excludes
NULL. After validating the query shape, the PostgreSQL renderer uses plain
`ASC` or `DESC` for direct primary-key terms on the root and inner-joined
sources. A left join can supply NULL for an absent key. Keep explicit
placement there, on all other columns and on aggregate expressions.
The optimization assumes a matching schema and adds no catalog queries.

Required and nullable binary reads share one implementation specialized
by return type. Check lifetime, bounds, OID and binary format before
handling NULL. Return the requested result directly, leaving length and
range validation to the codecs. The public row API, borrowed byte lifetime
and serialization requirements stay the same.

## D042 — Result-owned PostgreSQL type metadata

Accepted for P3. Extends D040 and D041.

The binary format and type of a column are stable within a buffered
result. For at least 16 rows, inspect the formats once and retain the
OIDs only when every column is binary. Otherwise keep direct checks.
The [threshold measurements](POSTGRES_MATERIALIZATION.md#p3-results)
show that the allocation costs more than it saves for a single row.
Single-row streams bypass this step entirely.

The move-only result owns one fixed-size array. Its address stays stable
through moves, so views can borrow it under the same weak lifetime check
and serialization rules as the PGresult. Replacing or destroying a result
expires its views. Prepared executions each get their own metadata.
Every access still checks the requested type before interpreting NULL
or bytes. Rebuild consumers because the buffer and view layouts changed.

## D043 — Checked SQLite extraction for required and optional values

Accepted for S1 and S2. Extends D017 and D018.

SQLite can return different storage classes in one result column.
Check the statement lifetime, row generation and column bounds before
inspecting each value. Read its storage class once, before invoking
any SQLite accessor that might coerce it. Report failures directly,
preserving the existing error codes and operations.

The four nullable primitive readers distinguish SQL NULL from empty
values. Text and BLOB views still borrow from the current row. Built-in
codecs share one conversion for required and present optional values.
Custom codecs retain their existing contract, including the NULL check
before calling their own reader. See the [measurements](SQLITE_MATERIALIZATION.md).

## D044 — Checked projection slots and batch ownership

Accepted for C1a and C1b. Extends D028, D029 and D040.

An owning dynamic row can outlive its projection. Keep field identity
in the variant index and let a reusable slot carry an expected position
and identity in the same scope. Check both before direct access. Search
by identity if the selection changed. Typed slots preserve the reflected
output type and nullability. Runtime slots expose the variant.

Use explicit `execute_batch` for eager runtime field selections. One
owner holds the decoded variants and one inverse field map. Read-only
views borrow both. A view can produce an independent owning copy when
all alternatives are copyable. Ordinary eager and streamed rows keep
their independent lifetimes. Sharing payload blocks between independent
rows could retain large neighboring values unexpectedly.

Use the existing ADL reservation callback to size one buffer when the
count is available. Otherwise grow the first block gradually and bound
subsequent blocks by row width. Decode each row directly into its block
using the same checked readers. Discard all blocks on failure. No row
view escapes before successful completion. Defer inline storage because
its cost depends heavily on the largest variant and outer vector growth.
See the [C1 measurements](DYNAMIC_PROJECTION_PERFORMANCE.md#implemented-apis).

## D045 — Correlating bulk insert keys

Accepted for B1. Return persisted keys in input order and keep the input
unchanged. A contiguous range lets the writer borrow values, revisit
supplied keys and split the work without copying entities. The full key
vector is the only result storage proportional to input size.

A multi-row RETURNING result may arrive in a different order. For keys
with value equality and swap support, check each input against the next
returned key and search the remaining group on a mismatch. By default a group has
at most 128 rows, further limited by backend parameter capacity (see D053). The
bounded search avoids a hash or ordering requirement for domain keys.
Missing or mismatched keys fail the call.

For generated or unmatchable keys, use a single execution per input.
This preserves association even for identical payloads. Guessing from
sequence values or relying on row order would make the API unreliable.
A fixed-size prepared operation owns at most two statement shapes.
The application controls rollback after partial execution or key errors.
See the [public contract](CRUD.md#bulk-inserts).

## D046 — Source-aware raw record decoding

Accepted for C2. D040 limits layout reuse to one execution. Raw SQL
callers can alternate statements or results in a single loop, so the
[public decoder](MAPPING.md#reusing-a-raw-record-decoder) checks the source
before reusing its layout. Weak ownership identity survives wrapper moves
and distinguishes allocator address reuse without extending native resource
lifetimes. SQLite tracks resets separately from per-row generations because
a new execution may recompile the same statement with a different layout.
PostgreSQL buffered rows share one result owner.

The internal per-execution decoder remains in place for managed queries,
including streams where individual PostgreSQL rows have distinct owners.
Backends without a raw source identity use their standalone row mapper.
Rebuild the SQLite driver and mapping consumers together.

## D047 — Explicit prepared SELECTs and cursor ownership

Accepted for C4a–C4e. See the [API and dispatch diagram](PREPARED_SELECT.md).
A query factory can express changing values using the existing operand
checks, paging rules and ownership model. Preparation consumes the shape
only. A move-only operation takes a fresh query of the original type on
every call. Keep one-shot execution available for changing structures
and infrequent calls. Omit a separate explicit parameter syntax.

Typed sources and joins are part of the query type. Store only runtime
clauses and output fields that can vary within a type, alongside the
source descriptors and native handle. Compare them exactly before binding.
This covers repeated field types, reordered outputs, changed IN arity
and grouping. A mismatch fails without replacing the statement.

Both ADL calls are in the common layer. Preparation selects an overload
using the connection, and execution selects an overload using its handle.
The existing binding visitor and eager, batch and streaming decoders
are shared with one-shot queries. Each execution gets fresh mapped
column resolution, consistent with D040 and D046.

SQLite cursors share the statement state exclusively with the prepared
owner until reset and binding cleanup. PostgreSQL uses single-row mode
on a named statement and the existing session drain and deferred close
mechanism. This lets a stream outlive its operation while preventing
overlapping use. Explicit close reports cleanup errors. Rebuild consumers
and both drivers together to link the new overloads.

## D048 — Count-only bulk inserts

Accepted for B2, with the public spelling updated in D053. Applications that only need a count can use
[`insert_many(db, rows, refql::without_keys)`](CRUD.md#when-only-the-count-matters).
Keeping the result type explicit leaves D045's key association and
error checks intact. Both paths use the same reflected input writer.
Only bound fields advance the parameter index between rows.

The count path omits `RETURNING` and sums the affected counts reported
by the backend. A trigger can skip an input. An empty range returns zero.
An error stops processing and discards the accumulated count. Transactions
remain caller-controlled.

By default the common layer caps groups at 128 rows and respects the backend's
parameter limit. Without key correlation, generated keys no longer force
single-row groups. A generated key alone still requires one `DEFAULT VALUES`
execution per row. A one-shot call prepares repeated full groups and
executes a short tail directly. No statement survives that call. See the
[measurements](BULK_COUNTS.md).

## D049 — Opt-in pipelining for generated keys

Accepted for B3. Preserve D045's key association by sending one prepared
execution per object and decoding results in submission order. A trigger
can suppress an insert without raising a server error. Other commands in
the same window may already have executed when the client detects the
missing key. Consequently, require explicit opt-in and a healthy,
caller-owned transaction at execution time. Leave recovery, savepoints
and commit to the caller. B1 and B2 remain available without this policy.

The common templates constrain the entity and use ADL for preparation
and execution. The PostgreSQL driver owns the nonblocking exchange,
checks the entire window before submission, drains through sync and
preserves the first input failure. Discard a session that cannot be
restored. No retry is implicit. The [window measurements](PIPELINE_PERFORMANCE.md)
support a 64-command compromise between throughput, memory and the
number of outstanding writes. See the [failure contract](PIPELINED_INSERTS.md#failures-and-recovery).

## D050 — Runtime pipeline windows and socket waits through libpq

Accepted for B3f–B3h. The PostgreSQL policy is now an aggregate with a
positive runtime window. Use `pipelined{}` for the default of 64 or
`pipelined{32}` for a smaller window. A prepared operation copies the
size. The SQL, result type and driver code are identical at every width,
so a runtime value lets applications tune buffering without instantiating
additional types. The common ADL interface stays unchanged.

Use libpq 17's `PQsocketPoll` in the driver and native benchmark to keep
platform-specific socket handling in the existing dependency. The call
reports readiness without identifying the direction. Monitor reads even
while flushing writes and consume available input after each wakeup.
The public API stays synchronous. The disconnect test terminates its own
disposable PostgreSQL session during an insert.

## D051 — Typed, composable execution policies

Accepted for C5. Keep single-policy ADL overloads and allow a backend
to accept a [set of policies](POLICIES.md) through the same operation.
Each policy names a category. Repeating a category is ill-formed even
when the runtime values agree. This lets independent backends introduce
mutually exclusive alternatives without a central registry.

The set owns values and uses type-based lookup. Option types determine
compatibility at compile time while numeric settings remain runtime
data. Operand order can produce different set types. Constrained header
adapters accept the supported permutations, reject unknown settings
and pass a concrete configuration to compiled code. The resulting plan
owns the settings needed after the call. PostgreSQL accepts the existing
pipeline policy directly or in a singleton set. The non-SQL test backend
exercises multiple policies without introducing new production strategies.

## D052 — SQLite rowid retrieval for ordered generated keys

Accepted for B4. Extend D024, D045 and D051 with an explicit
[`sqlite::rowid_keys{}` policy](ROWID_KEYS.md). Keep `RETURNING` as
the default. For large batches, completing a single-row insert and
reading the connection's rowid [saves time](ROWID_PERFORMANCE.md).
Reading it after an ignored insert could return a stale key. Require
statement completion and exactly one direct change, capture the rowid
before returning control to a callback and report no partial keys.

A prepared statement can be recompiled after another connection replaces
its table. Preparation alone cannot prove that the generated column is
still a rowid alias. Check the ordinary main table, primary key declaration
and absence of a separate primary-key index inside the caller's transaction
on every execution. A deferred transaction can fail to upgrade to a writer.
Propagate contention and leave recovery to the caller. This adds a fixed
cost to small batches and excludes autocommit. The policy reuses the
ordered writer and reader contract without changing the common layer.

## D053 — Bulk output and group sizing as common policies

Accepted for B5. Extend D045, D048 and D051. Remove the separate
count-only function and select its result with `refql::without_keys`
on both `insert_many` and `prepare_insert_many<T>`. The return type is
known at compile time. The common `key_retrieval` category makes counting
and SQLite rowid retrieval mutually exclusive. Grouped inserts accept
only complete sets of common options. The existing ADL path for ordered
generated keys still accepts backend-specific options.

Preserve the 128-row cap when sizing is omitted. A wider statement
can change which rows commit before an error and how often statement
triggers fire. Opt in with `batch_size{}` for a backend preference or
`batch_size{n}` for a positive runtime maximum. ADL keeps the optional
preference separate from the hard parameter limit. SQLite prefers 128.
PostgreSQL targets at most 512 rows and 4,096 bound values to limit
parsing and binding costs on wide records. Resolve the width once per
call or preparation. A reusable plan owns one or two statement shapes.

Cap supplied-key matching at 512 rows because reversed results can
require quadratic work per group. Reject sizing for generated or
unmatchable returned keys and for count-only records with no bound
columns. Those operations still execute one statement per object.
No new transaction, retry or partial result is introduced. See the
[grouping contract](CRUD.md#choosing-a-group-size) and [measurements](GROUP_PERFORMANCE.md).

## D054 — Bulk updates and erases by distinct key

Accepted for B6. Extend D024 and D053 with count-returning
[`update_many` and `erase_many`](CRUD.md#bulk-updates-and-erases). Require
equality-comparable keys and reject duplicates across all groups before
writes. A PostgreSQL UPDATE FROM with multiple source rows for one target
could otherwise choose an arbitrary value. Checking the entire input
also avoids changing the meaning of repeated keys when changing widths.
Key comparison must agree with the database representation. Misses
contribute zero. The library never creates a transaction or retries.

Use the same reflected writers and prepared update and erase callbacks.
PostgreSQL uses typed VALUES or IN to avoid one round trip per key.
SQLite [measurements](BULK_WRITE_PERFORMANCE.md) favor keeping its
reusable one-row statements. Both backends accept a maximum group size.
A prepared operation fixes the total count and owns at most two statement
shapes. Trigger frequency and partial writes can depend on grouping.

## D055 — Explicit count-only PostgreSQL binary COPY

Accepted for B7. Combine `without_keys` and `postgres::binary_copy{}`.
The PostgreSQL overload accepts precisely these two options. The strategy
category excludes pipelining and the single command excludes row-based
group sizing. Keep B5 as the default. COPY has different security and
trigger semantics and its setup costs matter for small inputs.

A [reusable plan](BINARY_COPY.md) retains the session, quoted SQL and
expected types. Require a caller-owned transaction so the table lock
keeps the physical OID check valid until COPY completes. Recheck each
execution because a plan can outlive a schema change. PostgreSQL binary
fields carry lengths and bytes without a type tag. Existing codecs
produce one encoded record at a time for a bounded output buffer.
On a local error or exception, abort the protocol and drain results.
An interrupted session that cannot be synchronized is closed. Preserve
server diagnostics and leave transaction recovery to the caller.
Raw buffered execution retains its previous rejection of COPY.

## D056 — Compact SQLite extraction and shared statement advancement

Accepted for S4a and S4b. Extends D043. A successful built-in codec read
used to pass its primitive through a second result capable of carrying an
owning error. The [driver](../src/sqlite/row_view.cpp) now returns a small
status and writes the primitive only on success. A single diagnostic
function maps failures to the existing codes, operations and messages.
Public row accessors use the same checks. Custom codecs still control
their own reads. Rebuild consumers with the matching SQLite driver since
the codec templates call new driver symbols.

The [statement implementation](../src/sqlite/statement.cpp) shares one
advance operation across eager, lazy and manual reads. It distinguishes
local precondition failures from SQLite errors with the same numeric code.
Eager SELECT and list operations pass a local view to the synchronous
callback. They retain the lifetime token, generation and per-value checks
because a callback can copy a view or run custom code. Manual and lazy
iteration retain their optional row result. See the [S4 measurements](SQLITE_MATERIALIZATION.md#s4-checked-extraction-and-eager-reads).

## Open design questions

| Topic | Question / decision trigger |
|---|---|
| Project identity | `refql` project/namespace established. D074 sets package and export names. D076 records the MIT License. Name availability remains open. |
| Error model | D017 and D018 cover driver and codec errors. How should query errors extend the model? |
| Codecs | D018 and D037 retain backend-specific codecs. Revisit additional physical types as needed. |
| Keys | D024 covers scalar keys and affected rows. D093 adds ordered composite keys. Generation remains scalar. |
| Annotations | D020, D021 and D024 cover single-column constraints and generation. D093 covers table-level key groups. |
| Compile-time SQL | D025 uses static descriptions and runtime SQL generation. Revisit SQL generation costs after measurement. |
| Async / threading | Is an async layer justified by a real consumer? Which executor owns blocking database calls? |
| Backend portability | D037 covers PostgreSQL 17. D087 adds connection-scoped schemas. |
| Distribution | D074 covers local packaging. Release distribution and public API stability policy remain open. |

## Alternatives not to pursue by default

- A complete SQL parser or database engine: outside project scope.
- Conventional macros or manual field registration as the automatic-mapping foundation: conflicts with the reflection learning objective.
- Replacing the project with an existing ORM: useful for comparison, not for implementing the intended core.
- A universal abstraction before implementing a working SQLite vertical slice: postpones useful validation.
- Automatic destructive schema changes: unsafe for durable application data.
- Mandatory coroutine/async interface for synchronous SQLite operations: adds semantics that must be justified and implemented explicitly.

## Decision log maintenance

For each consequential future decision, append an entry containing ID, date if known, status, context, chosen approach, alternatives, rationale, and consequences. Link relevant tests or implementation when they exist. If a prior decision changes, mark it superseded and link to its replacement. Keep speculative ideas distinct from established owner requirements.

## Initial Codex handoff

Read `AGENTS.md`, `README.md`, `ARCHITECTURE.md`, `ROADMAP.md` and this file. Continue from the baseline above rather than repeating the entire design discussion. Start M0 with a compiler feature probe and reproducible minimal build. Explain the unfamiliar language mechanisms as they are introduced. Do not implement the entire ORM in one pass.

## D057 — Ordered bulk lookups

Accepted for B8. [`find_many`](CRUD.md#bulk-lookups) is the bulk equivalent
of repeated `find`. A vector of owning optionals preserves misses and
duplicates, including across statement boundaries. A plain IN predicate
loses those distinctions. Reconstructing the order with a client hash
table would also require C++ equality and hashing to agree with database
collations. Both SQL backends left join indexed input positions to the
target, order by position and use the required key to detect a miss.

Reuse D054's fixed-count group planner with one binding per key and a
separate ADL read callback. Accept the cost of ordering and decoding
duplicates for predictable semantics. A caller needing a shared snapshot
across groups chooses the transaction isolation. See the
[lookup comparison](LOOKUP_AND_MUTATION_PERFORMANCE.md).

## D058 — Explicit scope for single-table mutations

Accepted for B9. [UPDATE and DELETE builders](MUTATIONS.md) share SELECT
predicate semantics, runtime resolution and the binding visitor. A distinct
builder limits the available operations to single-table changes. Requiring
either a predicate or `all_rows()` catches accidentally omitted optional
filters. Failed dynamic assignments invalidate the builder to avoid partial
writes. This guard cannot detect a tautology.

A typed chain encodes ordered target indices in its type. Dynamic changes
keep checked indices alongside owned member values, retaining optional
types for NULL binding. Bind assignments before predicate operands.
Prepared operations compare target order and predicate shape before
dispatch through ADL. One statement yields one direct count. Existing
key-based CRUD and per-key bulk changes retain their transaction and
duplicate handling rules.

## D059 — Borrowing text and binary values for one callback

Accepted for C8. Extend D027, D029 and D047 with an explicit
[callback API](BORROWED_VIEWS.md). Owning streams already bound record
storage. A consumer that reads bytes immediately can also avoid allocating
and copying each string and binary value. Keep ordinary owning results
unchanged and keep the cursor private to the synchronous traversal.

The [GCC 16.2 probe](../tests/cpp/define_aggregate.cpp) verified named
aggregate generation. Generate one view type per output record using
persisted members only. Original C++ identifiers support direct field
access even with renamed columns. Use the original metadata for SQL names,
the original types for checked reads and optional views for nullable data.
Typed outputs can use dynamic predicates. Runtime field lists keep the
existing dynamic row and batch APIs.

Use checked borrowing only for native text and bytes with matching
representations. Custom codecs still produce their own values. Both
drivers retain their current cursor rules and cleanup behavior, including
the PostgreSQL drain on early termination. Raw spans and string views
can escape the callback in C++. The caller must copy anything retained,
using `refql::own` for a field, tuple or record. The
[comparison](VIEW_PERFORMANCE.md) shows why borrowing remains opt-in.

## D060 — Shared SQL builder

Accepted for C10. The private [builder](../src/sql/builder.hpp) appends trusted
syntax, escaped identifiers and generated numbers to one statement-local
string. Reserving the final string alone left allocations in intermediate
column and placeholder expressions. Shape estimates allow normal growth
and never depend on the requested page size. Keep backend-specific
aggregate checks, ordering, schema qualification and paging in the drivers.
All user values still travel through bindings. Existing prepared handles
continue to skip SQL construction on reuse.

## D061 — Direct PostgreSQL bulk execution

Accepted for B11. For one statement, named preparation, description and close
incur extra PostgreSQL round trips. An optional ADL hook creates a
synchronous handle for a single group. It reuses the same statement
renderer, checked input writer, duplicate checks, lookup ordering and
affected counts as the prepared path. libpq sends typed binary parameters
with the SQL. Explicitly prepared plans and calls spanning multiple groups
still prepare every shape before execution. This preserves reuse and avoids
a late preparation error after earlier groups have committed. No additional
transactions, automatic retries or changes to group sizing are involved.

## D062 — Keyset pagination

Accepted for C6. Freeze the filter and order in an executable first page.
Each continuation copies sort values from a record and combines the strict
lexicographic boundary with the original predicate. Append the primary key
when absent to make ties deterministic. A single mapped key cannot guarantee
uniqueness after a join or grouping, so these shapes remain outside C6.

Typed non-nullable orders use fixed expression types. Runtime orders and
nullable values use the existing dynamic predicate representation to handle
changes in NULL tests and binding counts. Both use the same SELECT operations
through ADL. The application owns the continuation record and chooses any
transaction or snapshot needed for consistent reads across pages.

## D063 — Index-friendly PostgreSQL ordering

Accepted for P5. Use native PostgreSQL index ordering for all
required fields unless a left join can introduce NULLs. A redundant
NULL placement clause can force a separate sort on a required indexed
column. As with primary keys, this relies on the mapped schema matching
the database. Optional fields, left-joined columns and aggregates keep
explicit NULL placement.

## D064 — Composite indexes

Accepted for C11. Declare an index on the record using persisted column
names in order. At that location the fields cannot yet be reflected by
member name. Resolve each name against the final persisted descriptor at
compile time and expose only column positions to the backends. Validate
each full list independently of its physical name. Compatible validation
allows additional ordinary non-unique indexes. D072 later added index
directions and D093 added composite uniqueness. Expression indexes
remain outside the mapping.

## D065 — Composite keyset comparisons

Accepted for C6.1. A strict row comparison can use the entire ordered
index to seek to a page boundary. Represent the comparison explicitly
in the common predicate description. Each operand has one slot, with
typed tuples or owned dynamic values in order. The SQL renderers take
column identities from the validated order and bind each value once.
Prepared queries check the order as well as predicate shape.

Use the compact form only for two or more required fields sharing one
direction. A NULL can make a row comparison unknown and a mixed order
requires different operators on different fields. Retain the C6 expansion
in both cases. Index availability affects the plan and never determines
query semantics. See [measurements](ORDERED_PAGES.md).

## D066 — PostgreSQL index bounds for expanded page predicates

Accepted for P6. Native ordering from P5 allowed PostgreSQL to start an
ordered index scan far before the first qualifying row. For an exact
two-column page predicate, retain the original OR filter and append a
necessary row comparison. For ascending order, either `a > x` or
`a = y AND k > z` implies `(a, k) > (LEAST(x, y), z)`. The descending
case uses `<` and `GREATEST`. Replacing the whole predicate with one
comparison would be incorrect when the independent parameters differ.

Match only ungrouped single-source SELECTs with a limit, no offset, two
required built-in integer fields in one direction and the primary key
last. Reuse the validated parameter positions, including on prepared
plans. The driver needs no values or catalog reads to make this choice.
Keep the direct C6.1 row comparison for `keyset().after(last)`. See the
[measured plans and timings](ORDERED_PAGES.md#p6--postgresql-index-bounds).

## D067 — Opt-in PostgreSQL lateral lookups

Accepted for B12. Group width affects both round trips and the cost of
the plan PostgreSQL selects. The [measurements](LATERAL_LOOKUPS.md) show
that smaller groups sometimes avoid repeated table scans, while larger
groups can win when both plans use the primary key index. Keep the B8
join and sizing defaults. Avoid automatic catalog queries, plan probes
or thresholds in library calls.

`postgres::lateral_lookup{}` selects a correlated left join through
lookup-specific ADL hooks. The common planner still sizes groups and
checks the number of results. A limit of two rows per key exposes an
invalid second match to this check. A limit of one would hide it.
Only lookup operations accept this strategy, with an optional `batch_size`.

## D068 — PostgreSQL chunked streaming

Accepted for P7. The [scan measurements](CHUNKED_STREAMING.md) show that
amortizing result allocation across small rows can reduce client CPU
time. Larger chunks can delay the first row, increase memory use and
reduce the number of rows delivered before a server error. Keep single-row
mode as the default. Callers opt in per execution with
[`postgres::chunked{n}`](STREAMING.md#postgresql-chunked-streaming).
A prepared SELECT can change chunk size without changing its shape.

The common layer passes the complete policy to `open_select` via ADL.
Only the PostgreSQL cursor handles chunk boundaries. It retains one
result at a time and stores the current position at a stable address
across moves. A checked row tests its weak result owner before consulting
that position. This expires previous rows even within one result and
prevents an old row becoming valid again in the next chunk. Borrowed
bytes remain valid only through the synchronous callback. Early close
still drains the exchange before deferred session cleanup.

## D069 — Optional active waiting between PostgreSQL chunks

Accepted for P7f. A fast consumer of small records can repeatedly catch up
with the local PostgreSQL sender and sleep waiting for socket input. The
[wait budget comparison](CHUNKED_STREAMING.md#p7f--active-waiting) measures
the trade-off between elapsed time and client CPU. Leave both single-row
and ordinary chunked execution unchanged by default.

Combine `postgres::active_wait` with `postgres::chunked` per execution.
The PostgreSQL overload validates the budget and keeps it with the cursor.
Only when advancing past a consumed chunk does the driver check libpq
for available input. It uses a steady clock and spaces repeated probes
by 2 µs to limit empty reads. At expiry the existing blocking path
continues. `PQgetResult` still delivers rows, completion and server errors.
The first fetch, explicit close and destructor never initiate active waits.

## D070 — Optional PostgreSQL update key prefilter

Accepted for B13. The [group-size comparison](KEY_PREFILTER.md) shows that
a wider VALUES join can make PostgreSQL scan the target table. The tipping
point varies with the data and planner estimates. Keep existing defaults
and avoid hidden catalog queries or planner changes.

For built-in integer keys, `postgres::key_prefilter{}` adds a target
`IN` restriction to multi-row updates. The equality join still associates
each target with its own values. Both predicates share key parameters.
ADL selects the direct or prepared path after common sizing. Key checks,
affected counts and caller transaction boundaries stay the same. Erases
already restrict the target keys directly and retain their existing SQL.

## D071 — Branch hints on decoding and binding failures

Accepted for C12. Use `REFQL_UNLIKELY` on failed field reads and error
propagation in the shared decoder and PostgreSQL codecs. Keep the existing
SQLite extraction and stepping hints behind the same macro. NULL frequency
depends on the data, so optional NULL checks retain ordinary control flow.
All checks and diagnostics remain in place.

C12c and C12d apply the same hint to parameter validation failures.
SQLite checks statement readiness, parameter indices and invalid values.
PostgreSQL checks slot order, type and payload length. Binding SQL NULL
or an empty value remains an ordinary operation on both backends.

[`refql.hpp`](../include/refql/refql.hpp) checks each C++20 statement
attribute independently on GCC and Clang. Unsupported hints expand to
nothing. The [timings](BRANCH_HINTS.md) depend on query shape and compiler
code generation. Measure additional sites before extending the hints.

C12e extends this rule to shared SQL generation. Mark failures while
validating window projections, parameter counts, partition keys and sort
terms. Whether a query contains a window remains an ordinary branch.
The [M12–M14 audit](BRANCH_HINTS.md#window-validation) found that adding
hints more broadly could slow unrelated query shapes. Compare a candidate
with the same build without that hint and check the surrounding operation
on each affected backend.

## D072 — Explicit composite index directions

C11.1 extends D064 with `asc("name")` and `desc("name")` on persisted
names. Keep native ascending order for plain names to avoid changing
existing PostgreSQL indexes. Explicit directions on nullable fields follow
refql's query order. PostgreSQL needs explicit NULL placement to implement
that convention. Schema inspection compares direction and, where meaningful,
NULL placement. Single-column annotations and uniqueness remain unchanged.

## D073 — Disjoint keyset ranges

C6.2 extends D065 for mixed or nullable ordered continuations. A matching
declared index prefix in either direction and a page limit allow a single
`UNION ALL` statement. Each range fixes an equal prefix and advances one
field. Separate NULL ranges keep comparisons indexable without sentinel
values. The final required primary key breaks ties. The boundary stores
each non-NULL value once and a 32-bit NULL mask in the prepared shape.
Wider orders retain the original predicate.

SQLite can merge the ordered ranges. PostgreSQL gets a local order and
limit on each branch to bound the number of candidates reaching the final
merge. Branches share the filter and numbered parameters. Hidden ordering
fields stay inside the page when projecting a subset. Execution, lifetimes
and ADL dispatch remain unchanged. The extra planning work can cost more
near the start. See the [measurements](ORDERED_PAGES.md#directional-keyset-pages).

## D074 — Relocatable CMake packages

M11c and M11d extend D039. Retain the C++23 driver and separate C++26
mapping binary for each backend. Static and shared builds both linked
and ran from a moved prefix. Splitting the binaries lets a driver-only
consumer avoid reflection flags and lets packagers omit the compiled
schema code. Export the same target names from source and installation.
Load the common export unconditionally and discover database dependencies
only for requested backends.

Keep one include root. Use named include guards so repeated inclusion
works independently of how the compiler identifies files. Common headers
use `REFQL_<NAME>_H`. Backend headers use `REFQL_SQLITE_<NAME>_H` or
`REFQL_POSTGRES_<NAME>_H`. Shared SQL helpers, tests, examples and
benchmarks include their scope to keep guard names unique. Use a fresh
prefix and one compatible toolchain to avoid ABI mismatches.

Use experimental package version 0.1.0, exact version matching for
versioned requests and the full version as the shared library ABI tag.
The [packaging guide](PACKAGING.md) covers local builds. Publishing and
license selection are separate decisions. D076 records the license choice.

## D075 — Explicit Docker backend selection

The [development helper](DEVELOPMENT.md) builds common code by default.
`./dev sqlite` and `./dev postgres` each select one backend. Both CMake
flags are refreshed on configuration to prevent stale cache entries from
enabling another driver. The Docker images, CMake trees and packages use
separate names. Backend-independent tests run in all three configurations.
Examples and benchmarks require an explicit backend. Native CMake retains
its existing options for source consumers and combined builds.

## D076 — MIT License

The owner selected the [MIT License](../LICENSE) for refql to allow reuse
in open-source and proprietary applications with a short notice requirement.
The repository file is the source for CPack and all installed packages,
including the common headers. The relocation test verifies that the installed
copy matches it byte for byte.

## D077 — Scoped savepoints

M12a gives both C++23 transaction guards a common savepoint interface.
A caller can rewind repeatedly during batch recovery, then accept the
inner work explicitly. Only the outer commit persists it. Unfinished
guards discard changes because an early error return can leave a scope
without throwing. Invalidation follows transaction nesting. Deferred
cleanup respects a reserved session and outstanding marks block commit.

## D078 — SQL views, logical references and introspection

M12b and M12c extend M9. A read-only mapping describes an existing view
independently of its source SQL. An optional application-issued creation
operation uses a named projection and the existing SELECT renderer.
Keep parameters on reads and preserve SQLite's direct-only aggregate
checks by rejecting incompatible definitions. Logical references enable
typed joins without suggesting a database-enforced constraint.

Use the same compile-time naming rules for table, view and member
inspection. Runtime names are bound values. Return owning catalog data
and leave unavailable properties unknown. Validation checks exposed
shape and leaves data checks to the codecs. See the [contract](RELATIONS.md).

## D079 — Compose owned queries before dispatch

M13 keeps field references separate from bound values. Arithmetic operands
in a projection bind before filters and paging. Each subquery owns its
branches. Common code validates scopes and result layouts, then borrows
descriptions for a single ADL call. The SQL backends qualify nested
sources independently. Numbered parameters let a correlated condition
appear before an already numbered outer limit. This also keeps local
ordering and limits intact when rendering set operations.

## D080 — Explicit write commands and eager returning rows

Keep `insert(db, record)` for callers that need a key. An owned insert
command supports checked INSERT SELECT, explicit conflict targets or
a projection. Bind supplied values and let the database handle conflicts
in one statement. Preserve primary keys on updates. Eager RETURNING
finishes the command before handing rows to the caller. A decoding error
can occur after a successful write, so applications that need to undo
such writes must own a transaction. See [writing rows](RELATIONAL_QUERIES.md#writing-rows).

## D081 — Scoped CTE sources

M14 extends the owned query tree from D079. A CTE token identifies a
read-only source by record and tag. Its definition owns the query and
supplies the column order. Runtime projections must match the declared
layout positionally. Separate aliases allow repeated occurrences without
duplicating bindings. Common code checks dependency order and allows
one self reference in an explicit recursive step. The SQL backends
assign local names and leave materialization to the engine. A prepared
compound read captures runtime structure throughout the tree.

## D082 — Window projections and runtime specifications

Window expressions share typed projection decoders. Partition keys,
ordering and frame kinds are structural choices. Navigation arguments
and frame distances are checked bound values. A dynamic specification
owns its selections and `over` captures it by value. For mixed projections
the runtime prefix occupies one dynamic row and window results retain
their individual C++ types. Aggregate input checks remain inside the
aggregate. PostgreSQL result casts enclose the entire window expression.
Use a [CTE](ANALYTICS.md) to filter window output in another query scope.

## D083 — Explicit SQLite session operations

M15 keeps SQLite operations in `refql::sqlite`. The original open overload
retains SQLite's historical access fallback. An explicit options object
checks requested write access. Journal changes can persist and durability
settings affect application policy, so opening a connection never applies
a tuning profile. Neither timed lock handling nor WAL activation is implicit.

SQLite forbids competing operations on the backup destination. Reserve an
idle destination until the backup finishes, retaining both connection
states. BLOB handles and scoped subscriptions also retain their session.
An application can move the wrapper without invalidating native pointers.
A stop token lets another thread request cancellation while the owner
thread continues to make all SQLite calls.

## D084 — Native SQLite callbacks and capabilities

Connection-local function and collation registrations own their callables.
SQL functions default to direct-only and reserve the driver's internal
prefix. Catch function exceptions at the C boundary. Require nonthrowing
collations because a comparator cannot return a database error. Scoped
hooks reject duplicate registrations so guard destruction cannot silently
unregister another refql callback.

The [native guide](SQLITE_NATIVE.md) distinguishes optional link symbols
from functions and modules available on a live connection. Extension
loading is an explicit trusted-code operation. Enable just the C API for
the call and restore its previous setting. The reflected overloads reuse
the existing field metadata and SELECT binding order. New driver code
uses C++20 facilities alongside the project's existing result type.

## D085 — Native PostgreSQL controls and diagnostics

Keep the existing connection-string overload and unqualified BEGIN.
Structured options use separate libpq keyword values. Transaction keywords
come from checked enums, and session settings use bound arguments. Reuse
the normal read description and binding order for EXPLAIN. Give ANALYZE
its own entry point because it executes the command.

Copy PostgreSQL diagnostics before clearing the result. A trailing
`std::any` on `refql::error` lets the driver attach typed data to errors
from both common and native calls. This preserves value semantics and
keeps libpq out of common headers. The layout change requires a rebuild.
Notice subscriptions keep a stable callback address across moves and
contain exceptions at the C boundary.

## D086 — PostgreSQL cancellation and notification ownership

Keep normal execution synchronous. Only explicit cancellation creates
a second libpq handle. The stop callback runs on the requesting thread
and finishes before the execution wrapper returns. A late cancellation
can race with successful completion, so the server result is authoritative.

Reserve an idle connection for one LISTEN subscription and reject existing
subscriptions before claiming it. This keeps transaction boundaries and
notification consumption unambiguous. Use libpq for readiness waits and
close the session if cleanup cannot confirm UNLISTEN. See the
[native guide](POSTGRES_NATIVE.md) for lifetimes and error handling.

## D087 — PostgreSQL native values and qualified names

M16h–M16j extend D037. Keep the existing type mappings, including whole
seconds for `sys_seconds`. Explicit PostgreSQL types carry extra precision,
separate local and UTC timestamps, and preserve decimal scale and interval
components. Binary OIDs drive binding, decoding, DDL and validation.
Array shape and element OID are checked before allocating decoded elements.

Choose one mapping schema when opening a connection, defaulting to
`public`. Cache a quoted prefix for generated SQL and bind the unquoted name
during inspection. This keeps prepared plans and schema checks consistent
without session-wide changes to name resolution. Dots remain literal
identifier characters. Native operations can name a different schema
explicitly. Routine arguments still travel through binary parameters.

## D088 — PostgreSQL resources and protocol ownership

M16k–M16m and M16q reuse the driver's exclusive session reservation.
COPY input requires a caller-owned transaction. Failed producers abort
input and early consumer exits drain output before the connection is
reused. The existing typed binary insert path retains its OID checks.
Raw COPY is an explicit wire-format interface.

Large objects reserve the transaction until their descriptor closes.
Persistent objects require a separate unlink operation. Advisory locks
default to transaction scope. Session locks use explicit matching unlocks
because they can outlive transactions and accumulate multiple acquisitions.

The general pipeline shares the ordered insert transport and sync
boundaries. It accepts a bounded window of parameterized commands and
buffers the final results in input order. Restrict command forms so a
COPY exchange or transaction command cannot interrupt protocol ownership.
A failed command stops later windows and leaves recovery to the caller.

## D089 — PostgreSQL materialized views and administration

M16n–M16p treat materialized views as read-only reflected views. Native
inspection reports population and index status. Definitions reuse the
existing read renderer and reject bound values because the definition
persists. Refresh, table maintenance and extension changes are explicit.
The driver never schedules maintenance, installs extensions during open,
commits a transaction to allow VACUUM, or adds CASCADE to a drop command.

## D090 — One portable expected type for all language modes

M17b–M17c revise the result representation from D017. Define
`result<T>` as `refql::expected<T, refql::error>` in every translation unit.
Keep `refql::error` and the existing value, failure and exhaustion
semantics. The drivers and reflected callers exchange results directly,
including through function pointers in `operation_callback`. Selecting a
different representation based on the language mode would break that
contract. Rebuild all participants together after this change.

Use C++20 tagged storage and keep the active alternative alive across
throwing state changes. Void success uses an empty payload. The
[contract tests](../tests/cpp/portable_expected.cpp) run in C++20 and
repeat the shared operations against the standard implementation in
C++23. Keep the original standard-library probe independent. This step
leaves both driver and reflection build requirements unchanged.

## D091 — C++20 native drivers, C++26 reflected clients

M17d–M17i lower the public minimum of `refql::sqlite` and
`refql::postgres` to C++20. Compile each driver in strict C++20 even
when a newer compiler is available. Keep reflection flags on the common
reflection and mapping targets. The same driver binary serves native and
mapped clients using a compatible compiler and standard library. The
[callback test](../tests/cpp/mixed.cpp) sends an owning diagnostic through
a C++20 function and returns a move-only result to C++23 and C++26 callers.

Shared SQL generation uses C++20 ranges and an explicit recursive lambda
argument. PostgreSQL codecs and binary COPY share one byte-order conversion
using `std::endian`, `std::bit_cast` and `std::reverse_copy`. SQLite
binding and reading are runtime operations. Their wrappers no longer
declare `constexpr` because the owning diagnostic can contain `std::any`
and the result is non-literal in C++20.

Keep mapping enabled by default. `REFQL_BUILD_MAPPING=OFF` supports
building, testing and packaging on compilers without reflection.
`REFQL_INSTALL_MAPPING` remains a separate packaging choice for a full
build. The public headers, ADL requests and [result contract](ERRORS.md)
are shared across these configurations.

## D092 — Compact diagnostics for non-void results

C14c retains the D090 alias in every language mode. The former inline
diagnostic occupied 120 bytes on the pinned platform, making a checked
integer 128 bytes. Store the failure in a unique owner and keep the
successful value inline. Copy the diagnostic when copying a failure
because callers and codecs can enrich its message or details independently.
Moving a failed result transfers ownership without allocating.

Keep the inline layout for `result<void>` and other error types.
The [storage contract](ERRORS.md#diagnostic-storage) documents allocation
failure and moved-from access. All participants must be rebuilt because
the type name stays the same across the layout change. The
[contract tests](../tests/cpp/portable_expected.cpp) cover ownership,
callback propagation and rollback if copying a diagnostic throws.

## D093 — Ordered key and relationship groups

M18 represents a constraint as an ordered group of persisted positions.
A primary component participates in identity and is immutable in updates.
Only a complete declared group can establish uniqueness for an upsert
or a physical foreign key. This distinction prevents a tenant identifier
alone from accidentally selecting another user's record.

Reflection resolves group names and target members once. Scalar keys
keep their member type. Composite values own a tuple tagged by entity.
The existing ADL requests carry spans and bind callbacks, so the C++20
drivers can render all components without understanding reflected types.
Rebuild consumers and backends together because descriptor layouts changed.

A join introduces one source and may have several comparisons. Flatten
conjunctions into ordered ON terms for both builders and include every
term in prepared shape checks. Keeping them in ON preserves unmatched
rows of outer joins. See the [contract](COMPOSITE_KEYS.md).

## D094 — Separate opening configuration from session ownership

M19a–M19c add [C++20 factories](CONNECTION_FACTORIES.md) for independent
sessions. A factory shares only immutable opening arguments with its copies
and connections. An application can continue using an existing connection
synchronously while another caller opens its own session. No worker, queue
or pool enters the ordinary execution path.

SQLite can repeat a file-backed open. Reject extraction from temporary and
memory databases because the new session could silently address different
data. PostgreSQL conninfo and structured options can contain credentials.
Only opening through an explicit factory opts into retaining them in refql.
Reconstructing options from a live session would lose the distinction
between supplied options, libpq defaults and later session changes.

Use ADL for local session inspection. Each driver understands its own
reservations, transaction state and outstanding resources. An idle result
is a prerequisite for reuse. Resetting application state and checking remote
liveness require separate policies because they may issue commands or fail.

## D095 — Reserve pool capacity before opening a session

M19d–M19f add a [synchronous C++20 pool](CONNECTION_POOLS.md) around
the D094 factory contract. A move-only lease owns the concrete connection
at a stable address. Its weak link to the pool allows an outstanding lease
to finish after the pool owner is gone. Existing CRUD, queries and native
operations receive the ordinary connection reference.

Reserve one slot under the mutex before calling a factory. Opening,
inspection and disposal happen outside the mutex so slow connections
cannot prevent returns. Reserve idle storage during growth so returning
a lease during stack unwinding requires no vector allocation. An open
failure releases the reservation and wakes another waiter.

Use stop-aware condition variable waits and steady deadlines. A factory
may perform blocking driver I/O, so the cancellation boundary is the
claim on a slot. Session state that local inspection cannot verify
remains the borrower's responsibility. Discard such sessions explicitly.

## D096 — Pool checkout and retirement

M19g–M19i preserve the [existing pool defaults](CONNECTION_POOLS.md).
Optional ADL reset and validation run on checkout outside the pool mutex.
This lets the caller observe errors and keeps additional SQL out of lease
destructors. Replacement is opt-in and limited to one new connection
before the application sees a lease. SQLite restores the foreign key and
busy timeout settings it controls. Full isolation requires discarding the
session. PostgreSQL can discard session state and restore UTF-8.

A capacity reservation shares ownership between the pool entry and the
backend session state. The last owner releases it after native teardown.
This bounds the number of sessions even when a statement or transaction
outlives its lease. The reservation references the pool weakly, so escaped
resources cannot keep the pool or its factory alive.

A SQLite factory can open independent sessions on separate threads.
Each SQLite pool binds to its creator to prevent an idle connection
from migrating between threads. Foreign lease returns queue disposal on
the owner. PostgreSQL pools allow concurrent checkout of distinct sessions
and retain the existing exclusive-access rule for each connection.

## D097 — Scoped pool work and shutdown

M19j–M19l use synchronous callbacks returning `result<T>` so acquisition,
begin and commit errors flow through the same interface as application
errors. Pass the original connection by reference. Existing transaction
guards roll back unfinished work before the lease returns, including during
exception unwinding. Return the callback value only after commit succeeds.

Serialize lease delivery and shutdown with the capacity mutex. A caller
that has reserved a slot but is still opening or validating it cannot
receive a new lease after shutdown. Wake blocked callers and let outstanding
leases finish. This avoids blocking shutdown on a lease held by its own
caller. Destroy idle sessions outside the lock because teardown can
release a slot and reacquire that mutex.

[Statistics](CONNECTION_POOLS.md#statistics-and-shutdown) are snapshots
taken under the same mutex. They report capacity and wait activity without
issuing queries or adding an external metrics dependency.

## D098 — Worker-owned asynchronous execution

M20a–M20c make [background execution](ASYNC.md) opt-in. The same factory
can open an ordinary application connection and independent sessions for
a fixed number of C++20 workers. Creating and destroying each connection
on its worker preserves SQLite thread confinement and exclusive access
to PostgreSQL sessions. Ordinary driver calls acquire no queue or worker
dependency.

A bounded FIFO holds type-erased jobs with typed promises. A full queue
returns a ready diagnostic. Move-only callbacks can own inputs and each
future receives a result or an exception. Dropping the future does not
cancel accepted database work. The queue mutex covers admission and
removal only. Workers perform driver calls and destroy callbacks outside
that mutex.

Check local reuse eligibility before publishing a result. Discard a dirty
session and open its replacement on the next job. Surface the original
failure and never repeat the callback. Stop-aware waits let destruction
drain accepted jobs without trying to interrupt blocking driver I/O.

## D099 — Async operations and cooperative stop

Preserve `submit` for future consumers. Add `schedule` for a single-consumer
[operation](ASYNC.md) with cancellation, future extraction and C++20
awaiting. Completion and registration share a mutex so a finishing job
cannot miss a suspended coroutine. Resume outside locks, inline on the
publishing thread. This avoids a waiting thread per future and means a
blocking continuation can stall its worker or the deadline monitor.

A waiting job can be removed safely. Once a callback starts, a deadline or
cancellation requests stop through a token. Reporting cancellation after a
successful write could invite an unsafe retry. Preserve the actual outcome
and let explicit native cancellation hooks report driver errors. One
optional deadline monitor serves the bounded queue and active jobs.
Transaction jobs check for stop before committing and otherwise use the
same guard as synchronous scoped work.

Keep reflection in a separate C++26 header. Mapped jobs own their input
values and invoke ordinary CRUD and query functions on the concrete
connection. This keeps both native drivers and the executor usable in
C++20 and avoids a second dispatch layer.

## D100 — Completion, affinity and bounded delivery

M20g–M20k reuse the operation readiness signal for callback dispatch.
A caller can post the completion to an event loop without allocating a
waiting thread. The executor receives a copyable function with a shared
one-shot guard. Delivery failures reach a separate awaitable operation.

A prepared handle routes work to one worker through the existing bounded
queue. Other workers can skip jobs bound to a different session. Each
worker retains native plans locally and checks its outstanding resources
against the registered counts. Other users of `pool_reusable` keep the
strict idle requirement. A dirty session loses all its plans. Releasing
the last ticket wakes the worker for cleanup even when no work is pending.

Keep a streaming cursor inside one job. Transferring owning rows through
a bounded queue avoids sharing a connection or a borrowed row with the
consumer. This occupies a worker until exhaustion or cancellation. Closing
the pool wakes blocked producers even in drain mode to avoid a join
depending on a reader that may have stopped. See the [async guide](ASYNC.md).

## D101 — Caller-owned memory resources

C18a–C18l keep [PMR allocation](PMR.md) explicit and local. The caller
owns the resource, chooses its upstream policy and controls when storage
can be reclaimed. Returning an aggregate with ordinary C++ lifetime rules
allows an application to share one arena across multiple operations.
It also makes resource lifetime and synchronization caller responsibilities.

Group the public allocator-aware types and materialization helper under
`refql::pmr`. Reuse the standard PMR containers by alias so the C++20
codecs and C++26 result types share the same allocator protocol. Keep
the original C18 and M23 spellings for source compatibility.

Generate a distinct aggregate for the persisted members. Construct each
supported field with its destination allocator, including empty and
nullable values. Moving into an already constructed member can retain
the wrong allocator. The C++20 drivers expose separate codec headers.
A resource overload on an existing codec lets a domain type construct
its own nested storage directly. For explicit copies, the standard
uses-allocator protocol selects its allocator-extended constructor.

Choose result storage at execution because the same prepared query may
serve requests with independent lifetimes. Keep the existing ADL boundary
and pass a resource-aware decoder and container to the same collectors.
A key vector retains its original key type so lookup and key comparison
continue to work. A mapped record can change its field types. No global
allocator replacement or library-owned arena is needed.

Measure the ordinary result's retained buffers and instrument PMR in
a separate pass. This keeps allocation counters out of timed paths.
A monotonic arena reduced teardown costs on allocation-heavy records,
but vector growth retained old buffers. Allow a caller capacity hint
without issuing an extra count query. The [end-to-end runs](PMR.md#end-to-end-results)
compare both cases. Ordinary allocation remains the default.

## D102 — Explicit batched relationship loading

Keep entity definitions independent of result cardinality. An explicit
[include](RELATIONSHIP_LOADING.md) selects the direction and result shape.
Use ordered relationship tokens for composite endpoints, and infer a
junction direction only when exactly one of two endpoints matches the
root. Runtime names resolve against the same metadata. The graph is
finite even when a relationship points back to its own type.

A flat join repeats root payloads and multiplies sibling collections.
A query per root incurs a round trip per parent. Batch at most 128
parents, reusing a fixed statement per edge. A bound active count
excludes padded positions from the final batch. Matching by position
preserves repeated keys and database comparison semantics. Use a
partitioned row number only for per-parent paging. Keep the ordinal
and any extra projected keys out of user results.

Collect children across a batch sequence before descending that path.
This trades scratch space for predictable statement counts. Streaming
bounds root rows per page and completes each SELECT before reusing the
connection. Offset paging adds primary key tie breakers and can become
expensive on late pages. Consistency across statements remains a caller
transaction decision. Async submission owns the query and retains worker
affinity. Result storage follows [D101](#d101--caller-owned-memory-resources).
See the [comparison](BENCHMARKS.md#m23-relationship-loading) for the
different cost of local and client-server reads.

## D103 — Correlated relationship predicates

Reuse [M23 paths](RELATIONSHIP_LOADING.md) to express existence and
counts independently of loading. A join can multiply the root rows
before paging. A correlated test keeps the root cardinality and lets
the database choose a semi-join or an indexed probe. Retain SQL equality
for composite and nullable keys. Count matching rows, including duplicate
junction entries. Keep the choice of [alternative plans](BENCHMARKS.md#m24-relationship-predicates)
explicit because selectivity and available indexes matter.

Check typed fields before lowering to the same owned predicate tree as
runtime builders. This allows runtime endpoints and variable-length lists
without encoding each child type in the root operand variant. Preserve
exact scalar types for driver binding. Custom domains can supply
[`relationship_operand`](RELATIONSHIP_PREDICATES.md#custom-domain-operands)
by ADL. This extra conversion is necessary when the root builder has
erased the child type. It prevents implicit conversions from silently
changing the database representation.

Keep correlations inside the existing query and mutation descriptions.
Prepared shapes include nested predicates, links, projected and ordered
counts. Values can change independently. SELECT binds projection operands,
WHERE leaves, HAVING, ordering and paging in that order. A count comparison
binds its filters before its threshold. An UPDATE binds assignments first.
No extra connection, transaction or child execution is needed.

## D104 — Composable numeric projections

M25 kept the compact M13 representation for single field-led operations.
[D115](#d115--generated-statement-trees) supersedes this choice and the dispatch-local storage below.
Use a postfix program for [nested numeric projections](RELATIONAL_QUERIES.md#nested-arithmetic).
A field or parameter pushes a value and each operator consumes its inputs.
This keeps C++26 reflected types out of the C++20 drivers. Typed trees
supply static node arrays, while runtime-selected fields use dispatch-local
storage. Prepared reads snapshot runtime programs independently of values.
Selecting the expected output type before decoding keeps the ordinary
and PMR decoders identical to those used by typed projections.

Apply domain checks at every intermediate step. SQLite can promote integer
overflow to REAL or turn a zero divisor into NULL. Check the divisor
and the value of each node with the existing direct-only function.
PostgreSQL checks its native signed widths. For narrower domains and
finite floating-point values, give each guarded result a local alias in
a scalar subquery. The guard can then refer to that value several times
without repeating a subtree in the generated SQL. This adds query levels
and may affect the plan. The [renderer test](../tests/query/sql_builder.cpp)
checks SQL size as depth grows. Database parser limits still apply.

## D105 — Scalar expressions in SELECT queries

Use the [same scalar functions](RELATIONAL_QUERIES.md#scalar-expressions)
for reflected fields and fields checked by `resolve_as<T>`. The result
type is known before execution. Infer nullability from the reachable
value positions in CASE and the presence of a required fallback in
COALESCE. Preserve NULL for explicit numeric casts. Restrict conversions
to numeric types because the engines disagree on parsing arbitrary text.
Truncate floating-point values toward zero for integer targets and check
the range before accepting the result.

Keep the postfix representation. Variadic nodes record arity and predicate
leaves refer to the existing predicate descriptions in traversal order.
This keeps relationship scopes and variable-length inputs available in
CASE. Extend the existing storage for bound filters and sort expressions
so a query can mix ordinary columns, scalar expressions and correlated
counts without a new ADL entry point. The additional storage is needed
only when the builder captures a computed clause or runtime shape.
Prepared execution compares the full structure, including nested conditions,
before rebinding. Reusing an expression in several clauses produces a
separate SQL expression and parameter sequence at each occurrence.

## D106 — Computed keys and aggregate inputs

Bind a computed grouping key once and reuse its numbered parameters in
SELECT, HAVING and ORDER BY. PostgreSQL can treat two parameter numbers
as different expressions even when they receive equal values. Compare
resolved programs, including nested conditions and operands, before
substituting key references. This also keeps differently bound keys
distinct on SQLite. Prepared queries snapshot the references and program
structure so consistent changes to operand values remain possible.

Keep computed aggregate arguments and FILTER predicates in the original
row scope. A grouped expression sees only keys and aggregate results.
For direct columns retain the backend input checks and collation. A
conditional check prevents an excluded row from triggering a conversion
error. Compute window arguments before applying the frame and finish
PostgreSQL aggregate result casts after OVER. Both dynamic and typed
windows expose the same ordered description through existing ADL calls.
See the [cross-backend tests](../tests/query/reductions.cpp).

## D107 — Expressions in writes and correlations

Use the SELECT expression validator and renderer for computed assignments,
RETURNING and correlated comparisons. M25 kept the compact field and single
arithmetic assignment paths. [D115](#d115--generated-statement-trees) replaces the latter. Programs travel separately from operands,
so the existing ADL operations and codecs still own execution and binding.
A nested relationship count keeps its parent source index even after a
dynamic filter moves into a joined query.

Keep RETURNING local to the affected row on both engines. SQLite hides
the target alias in this clause. Render unqualified target columns and
reject correlated subqueries to prevent an inner column from capturing
the reference. Compute related values in SET or read them in a SELECT.

Number correlation parameters after both complete input queries. The SQL
can reference those slots earlier, so adding a correlation leaves both
branches' binding order intact. Prepared statements compare the programs
and nested choices as well as result columns. Reuse the same check for
the source of INSERT SELECT. A different resolved field or conflict action
can change the SQL while leaving the C++ command type unchanged.
See the [shared tests](../tests/query/expression_writes.cpp).

## D108 — Running computed queries

Keep expression evaluation in the backend across execution modes. An
async job snapshots the query and uses the same synchronous operations
on its worker. Add `async::prepare_insert(workers, command)` alongside
the record overload so INSERT SELECT, upserts and computed RETURNING
retain the synchronous shape checks and the worker's session affinity.

The output layout determines the decoder. Fixed projections support
borrowed callbacks even when inputs were chosen at runtime. Batches
retain their runtime column layout and can use computed filters and
ordering. Only owning rows cross the async stream boundary. The caller
remains responsible for any supplied PMR resource.

The [shared tests](../tests/query/expression_modes.cpp) compare a combined
calculation and filtered window against a handwritten SQL view and
known rows. The [C++20 test backend](../tests/query/range.cpp) checks
program structure and binding order independently of SQL execution.

## D109 — SQLite checked arithmetic

Choose the mapped domain and divisor policy when generating SQL. Both
SQLite renderers use the same function names as the connection registry.
Registering 22 additional deterministic, direct-only functions per
connection saves dispatch on two constant arguments for every check.
Each numeric callback reads the value once and returns the validated
number directly. Keep `refql_checked` available for existing SQL and
share the range checks with aggregate validation.

CASE, COALESCE and NULLIF return an input or NULL. The validated program
requires every candidate result to have the same domain. Leave checks
inside their original branches so SQLite can skip unused alternatives.
Omit the outer check only when the node is not a divisor and no immediate
child is a separately rendered group key, reduction or relationship count.
Those leaves can bypass scalar validation. Retain every arithmetic result
check, including intermediate results that could overflow before a later
operation brings them back into range.

The [measurements](BENCHMARKS.md#s6-sqlite-checked-arithmetic) compare
the two changes separately and together. SQLite still performs the
arithmetic. PostgreSQL rendering and the common expression API are unchanged.

## D110 — Conditional upserts

A record upsert owns the candidate row. Keep the existing automatic
replacement of non-key, non-target columns until the first explicit SET.
A conflict predicate applies only to the update. A false or NULL predicate
skips it and produces no RETURNING row. Reject contradictory actions
instead of discarding assignments or a condition.

Use the existing field and scalar machinery with two source positions.
Position zero denotes the stored row and position one the proposed row.
This keeps unqualified fields unambiguous. Both typed and runtime builders
lower to the same owned assignments and filters. A plain record insert
or typed upsert without customization carries no assignment storage.

The existing `prepare_insert_handle` ADL call receives an optional borrowed
mutation description. C++20 drivers render the assignment and predicate
using the UPDATE checks, with conflict-specific aliases and restrictions.
The prepared handle snapshots the action shape. Rebinding may change values
while preserving source positions, destinations and parameter order.
No extra read, transaction or retry is implicit. See the
[guide](RELATIONAL_QUERIES.md#conditional-upserts) and
[shared tests](../tests/query/upsert.cpp).

## D111 — PostgreSQL one-shot writes

Keep server-inferred parameter OIDs for prepared statements and for
one-shot writes built on them. Supplying client types to `PQexecParams`
can silently enable assignment casts. For example, PostgreSQL can store
a double value of 1.75 as integer 2 after schema drift. Comparing the
exact parameter count and binary OIDs before execution catches this.

Use libpq pipeline mode to send Parse and Describe together, then leave
pipeline mode before binding. Only ephemeral write handles opt into
the second exchange through ADL. Send Execute, Sync, Close and Sync
without waiting between them. The first Sync preserves the transaction
boundary and lets Close run even after an execution error. Drain both
responses before decoding RETURNING. Preserve the first server failure,
restore the connection mode and discard an unsynchronized connection.
No implicit transaction, retry or statement cache is added.

This removes two client waits on successful one-shot writes and one
when setting up a reusable statement. Repeated execution of an existing
plan is unchanged. See [tests](../tests/postgres/oneshot.cpp) and
[measurements](BENCHMARKS.md#p8-postgresql-one-shot-writes).

## D112 — Constant evaluation of SQL expressions

Use one header-only C++20 parser for runtime and constant evaluation.
The backend entry points choose precedence, quoting and syntax options.
A bounded lexer retains byte ranges. A Pratt parser builds one subtree
per operand, consuming them in order when it creates a parent. The
builder checks the order and depth. Children always precede their
parents, so postorder traversal is a linear scan. Preorder traversal
uses an explicit stack. Destruction requires no recursive walk.

The owning `refql::sql::ast::tree` stores nodes, variable-length child
lists and the original source in contiguous containers. Node identifiers
and text offsets remain valid across deep copies. A `tree_view` borrows
from one owner and must be discarded when that owner moves, is assigned
or dies. Access outside a tree's bounds throws `std::out_of_range`.
Syntax failures return an owning `parse_error` with a byte range and a
bounded excerpt. Depth limits apply to both parsing and tree height.

A constant evaluation can allocate temporary vectors but cannot retain
those allocations. For a persistent constant, `make_static_tree` invokes
a deterministic builder twice, first to measure storage and then to fill
a `static_tree` with exactly sized arrays. This works for variant nodes
on GCC 16.2 in both C++20 and C++26.

```cpp
#include <refql/sqlite/parser.hpp>

namespace ast = refql::sql::ast;
inline constexpr auto total = ast::make_static_tree<[] {
    return refql::sqlite::parse_expression("quantity * unit_price");
}>();
static_assert(total.size() == 3);
```

[Tests](../tests/sql/ast.cpp) exercise arithmetic, comparisons, Boolean
predicates, NULL tests, BETWEEN, IN, calls, CAST, CASE, special values,
literal spellings, limits and failure locations. This stage accepts a
subset of expression syntax. It neither executes SQL nor resolves
columns, types or function semantics. Catalog extraction, semantic
analysis, comparison and reflection integration remain separate steps.

## D113 — Comparing schema expressions

Keep syntax, resolution and catalog I/O separate. The same spelling can
refer to different persisted columns under the two engines' quoting
rules. The same cast can be redundant in PostgreSQL and change a
SQLite value's runtime storage class. Resolution therefore belongs to
each driver. A shared implementation records type and nullability hints
and the dependencies of each expression. It never consults a live
connection. Inspection is a separate, explicit ADL operation.

Structural equality ignores locations and preserves node order and token
spelling. Normalized comparison uses the symbols established by resolution.
Compatible comparison can skip a proven PostgreSQL identity cast on a
column outside index contexts. Preserve operand order and avoid folding
values. Overflow, NULLs, overloads and expression-index matching make
algebraic rewriting unsafe. Semantic comparison returns indeterminate
when knowledge is incomplete. Keep missing definitions, catalog errors,
syntax errors and semantic mismatches distinguishable.

The [C++26 bridge](../include/refql/reflection/expression.hpp) builds
postorder nodes and their spelling in one pass. An explicit field index
type lets the compiler defer its initializer until the enclosing record
is complete. A [local annotation probe](../tests/sql/reflection.cpp)
exercises that property. M25 runtime binding and checked arithmetic
remain independent of native schema expressions. [D117](#d117--omission-database-defaults-and-generated-columns)
covers the public annotations and schema validation policy.

## D114 — Eager task frame lifetime

GCC 16.2 can access coroutine frame bookkeeping after a worker has
already resumed the coroutine and reached its end. This can race with
frame destruction during the original call ([GCC PR 127320](https://gcc.gnu.org/bugzilla/show_bug.cgi?id=127320)).
Keep `initial_suspend()` eager so calling a task still starts its work,
including when the caller never waits for the result.

The task holds a move-only guard pointing into the existing frame.
The guard and the final awaiter each perform one acquire-release
`test_and_set` on a flag in the promise. If the task releases first,
the final awaiter returns false and the coroutine destroys itself.
If the final awaiter arrives first, the frame remains suspended until
the guard destroys it. The exchange is the awaiter's last access to the
frame because another thread can destroy it immediately afterwards.
This keeps result publication independent of when the caller consumes
the task and adds no allocation or waiting thread. A retained task can
extend the lifetime of parameter copies. See [the guide](ASYNC.md#coroutines).

The [regression test](../tests/cpp/async_task.cpp) checks both cleanup
orders and races nested coroutine startup against worker resumption.
ThreadSanitizer reported the race with the previous implementation.
Keep this test when evaluating a compiler upgrade.

## D115 — Generated statement trees

Use a [semantic statement AST](AST.md#generated-statements) for generated
queries. A schema expression needs token spelling and locations. A bound
query needs resolved column identities, checked C++ domains and references
to operands. Keeping separate node layouts avoids carrying unused parser
data through every query. They share the flat, indexed storage model.
The two SQL engines retain their own quoting, domain checks, execution
protocols and planning decisions.

The old compound SELECT already branched into child statements. A join
already linked two resolved columns. Keep those structures, their
validation and their SQL spelling. In contrast, the old postfix expression
arrays required render-time reconstruction. Builders now link scalar and
predicate children directly, including fixed trees at compile time. Each
subtree is contiguous and can be copied without rebasing internal edges.
Traversal follows child, sibling and parent distances without a scratch
stack. A statement borrows separate typed ranges so it can share static
parts while its dynamic parts grow independently.

Replace the special arithmetic representation from D104 and D107. One
operator and a nested expression now follow the same checked traversal.
Projection and assignment nodes reference their children explicitly.
RETURNING borrows the same views as SELECT. A prepared handle takes its
own snapshot when needed. This removes a second arithmetic renderer and
reduces the size of every projection term. It can change SQL spelling for
a single operation, including explicit PostgreSQL parameter casts.

The caller can supply a memory resource for dynamic query nodes.
Retaining runtime trees saves work on repeated dispatch but enlarges
some query objects and can move costs into construction. The
[paired measurements](benchmarks/m28.md) separate these effects.
[Low-level drivers](BACKENDS.md#statement-trees-and-binary-compatibility)
and their clients must be rebuilt together.

## D116 — Runtime projection ownership and tree growth

Keep a single linked representation of a projected runtime expression.
Separate the operands needed for binding once the projection has built
its tree. This reduces retained storage and avoids duplicating trees when
a query is copied. It also means the binder must preserve the order of
local and nested parameters independently. Mixed CASE predicates record
the positions of nested parameters. Typed operands still reach their
original codecs.

Use known scalar lengths for a single reservation. For incremental
composition, reserve a complete append with geometric growth so a long
chain keeps amortized linear storage growth. Moving an existing range
into a projection requires matching allocation resources. Otherwise
copy the nodes into the projection's resource. This keeps the caller's
[arena lifetime](AST.md#building-runtime-projections) and prepared
snapshot rules intact. See the [C21a–C21c comparison](benchmarks/c21.md).

For Boolean composition, keep ownership at the public boundary and pass
the owned right predicate to the internal append operation by rvalue
reference. Complete predicates have known widths. Link their roots
directly after appending the right subtree. Reserve the destination
before transferring operands so a failed growth in a caller arena leaves
the existing predicate intact. Keep scalar attachment and structural
validation shared with the existing paths. A specialized Boolean
validator would duplicate safety logic for a small additional gain.
See the [C21d–C21e measurements](benchmarks/c21de.md).

## D117 — Omission, database defaults and generated columns

Keep the existing generated-key flag for identity retrieval. Use a separate
write policy for computed columns so they can be returned and decoded
without becoming parameters. A defaulted field is writable. Full records
always supply its value. Only a missing target invokes a database default.
This keeps a disengaged optional equivalent to SQL NULL.

The reflected definition owns static schema trees independently of the
ordered INSERT targets. Native DDL uses the M27 resolver and renderer.
Functions installed on a single SQLite connection would make the schema
depend on the application opening it, so generated arithmetic uses native
SQL semantics. Exact validation compares parsed definitions and storage.
Compatible validation permits extra defaults and equivalent generation
with different storage. Unsupported comparisons remain visible issues.
Explicit inspection keeps catalog I/O off the CRUD path.

Both partial builders produce the existing ADL statement shape. Their
writers bind in target order, and prepared plans check that order before
execution. Bulk record paths derive widths and parameter slots from the
same write policy. See [the usage guide](DEFAULTS.md).

## D118 — Row-local schema expressions and named indexes

A CHECK or index can reference several fields. Define `schema_of` next
to the complete entity and find it through ADL on `std::type_identity<T>`.
This lets authors use reflected fields, including renamed fields, without
repeating persisted names or trying to reflect an incomplete record.
Named objects have explicit identity during validation. An index that
only covers some rows or compares computed values cannot establish the
whole-table field uniqueness needed by foreign keys and UPSERT.

The compiler builds static expression trees for DDL. Queries can opt into
the same native semantics with `schema_expr<[] { return ...; }>`. Each
lambda expression has its own type, so equal-shaped expressions containing
different literals cannot share the wrong prepared description. The
renderer substitutes qualified field references into a trusted static
fragment. Only the schema builder can construct this fragment. Runtime
values outside the factory remain bound. This distinction preserves
ordinary checked arithmetic while allowing an indexed expression to
match the SQL the optimizer sees.

Inspection uses SQLite schema tokens and PostgreSQL catalog functions.
Comparison preserves key order and casts in index contexts. PostgreSQL's
deparser adds casts to text and negative integer constants, so validation
also checks the corresponding spelling of those declared literals.
Unknown expressions remain diagnosable. Neither schema inspection nor
validation executes catalog expressions. See the [guide](CONSTRAINTS.md)
and [measurements](benchmarks/m30.md).

## D119 — UTC instants and fixed-duration expressions

M31 keeps the whole-second contract from D087. The common type vocabulary
now includes civil days, millisecond and microsecond UTC instants, time
of day and fixed integer durations. PostgreSQL keeps its local timestamp
and mixed interval codecs. A duration is stored as a signed count in the
declared unit. This avoids assigning a fixed length to a calendar month
and permits exact integer aggregation. The unit is part of the C++ type
and the prepared expression shape. Physical schema inspection cannot
infer it from a bare integer.

Typed construction, runtime field selection and backend validation share
the same temporal arithmetic rules. The query AST uses existing operation
and domain fields. Amounts are bound values. A database statement clock
is an explicit expression, so a long transaction can observe time advancing
without changing how existing column defaults work. UTC calendar shifts
clamp the civil day to the destination month. Explicit casts truncate
toward zero, while floor rounds toward the earlier boundary.

SQLite evaluates signed ticks and civil arithmetic in a checked C++20
callback to retain microsecond precision. PostgreSQL uses UTC conversions
and fixed-width bins to check the precision of timestamp fields. Stored
schema expressions use only deterministic native SQL for supported direct
calendar projections. A unary field projection keeps its type identity
without a tuple, which lets GCC reflect the constant in an annotation.
Both DDL and reusable query fragments lower the same projection so an
expression index can match. See the [guide](TEMPORAL.md) and
[SQL comparison](benchmarks/m31.md).

## D120 — Fixed-point decimals and currency tags

M32 stores a signed 64-bit coefficient on both backends. This preserves
integer indexing, binary transport and identical range limits. An external
SQL consumer needs the unit and scale. The table catalog cannot establish
either one. Applications own unit changes and data migration. PostgreSQL's
native numeric codec remains a separate choice for arbitrary precision.

Scale belongs to each AST domain. Tags are compile-time types or stable
per-type identities while a dynamic expression is being checked. Passing
them into the SQL renderer would add no information to the calculation.
This keeps the existing scalar and projection size budgets. Rounding
affects SQL generation and participates in prepared shape comparison.

C++20 has no portable wide integer or fixed-point decimal. Use standard
integer conversion, limits, arrays and midpoint, plus bounded base-ten
limbs for products, aligned sums and exact division. The fixed upper bound
follows from 64-bit coefficients, scales through 18 and signed SQL row
counts. Checked arithmetic returns errors on the host. A database error
aborts the statement under the normal backend transaction rules.

Only the final sum or average must fit. SQLite's native SUM can overflow
before larger positive and negative terms cancel. Its AVG uses floating
point. Use one wider accumulator with inverse updates for sliding windows.
PostgreSQL uses SUM over BIGINT with a numeric result and exact quotient
and remainder for averaging. Round once at the requested scale. Keep
persistent expressions within a deterministic native subset so other
connections can write without installing refql callbacks. See the
[guide](DECIMALS.md) and [measurements](benchmarks/m32.md).

## D121 — PostgreSQL decimal aggregates

The physical type of a mapped column is fixed for one execution.
For a direct decimal sum, inspect the field of a typed NULL of the
relation's row type in an uncorrelated subquery. PostgreSQL can evaluate
this as an InitPlan. The guard stays inside the aggregate's FILTER, after
the user's condition. A participating row with the wrong type still fails
with SQLSTATE 22P02 even when its value is NULL. An empty input needs
no check. A prepared statement sees a changed column type on replanning.
This requires no client-side schema cache or additional database call.

An average counts the same field with the same filter and frame as its
checked sum. Computed inputs retain their expression in both aggregates
because an operation such as COALESCE can change which rows contribute.
For eligible direct field averages, an inner SELECT names the wide sum
and count once. This keeps repeated copies of the guard subquery out of
the rounding expression. The outer SELECT applies scaling, exact quotient
and remainder, the requested rounding rule and the final BIGINT cast.

Ordered and window queries keep rounding at the original query level.
CTE fields have no independent relation type, so they retain the original
input check. See the [measurements](benchmarks/m32.md#p9-postgresql-decimal-aggregates).

## D122 — JSON storage and typed paths

SQLite and PostgreSQL have incompatible JSONB storage formats. Use UTF-8
at the C++ boundary for both document types. This permits portable owning,
PMR and borrowed records without a DOM dependency. Serialization still
costs time for binary documents. PostgreSQL uses its versioned wire value.
SQLite uses native conversion functions, checks the physical class and
validity at materialization, and includes validity constraints in DDL and
explicit schema comparison. Native wrappers remain independent.

A path owns typed key and index segments. Binding a segment per placeholder
keeps user keys out of SQL and makes prepared shape comparisons distinguish
object keys from array indexes. Scalar extraction checks the JSON kind
before conversion. Subtree extraction preserves a JSON null, and inspection
distinguishes absence, JSON null and an SQL NULL document. Mutations reuse
the scalar tree, input bindings and ADL execution of ordinary updates.

Schema expressions use the smaller deterministic subset of fixed paths.
The same native lowering feeds generated columns, CHECKs, indexes and
indexed queries. A runtime key cannot generally use that expression index.
PostgreSQL mutations use JSONB operations, so callers retaining the
original spelling should preserve a separate copy. See the [guide](JSON.md)
and [measurements](benchmarks/m33.md).

## D123 — Checked JSON extraction

For runtime paths, reuse one lookup when the engine preserves enough
information to validate the requested type. Typed and dynamic queries
share this decision. Keep fixed schema expressions unchanged so generated
columns and expression indexes continue to match.

SQLite's `->` preserves the token spelling. A direct-only deterministic
callback checks complete integer consumption and the mapped range.
`jsonb_extract` separates text from binary containers. Select the available
operations from the linked library version and retain the original checks
where necessary. Decode booleans directly from `json_type`.

PostgreSQL can match boolean tokens under the C collation. For nonempty
JSON paths, preserve the token's quotes through extraction. Replace strings
and containers with an empty token before integer input conversion to keep
their contents out of diagnostics. Wrong kinds still produce SQLSTATE
`22P02`, though the message can differ. Keep the original raw JSON root
handling for surrounding whitespace and the JSONB integer checks because
a direct JSONB cast can round a fractional number. See the
[comparison with SQL](benchmarks/m33.md#s7-and-p10).
