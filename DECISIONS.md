# Architectural decisions and handoff context

This log records the outcome of an earlier ChatGPT discussion, not a verbatim transcript. It distinguishes explicit owner intent from proposed design directions and unresolved implementation choices. Do not treat illustrative code as a compiler-verified contract.

Status vocabulary:

- **Established intent:** explicitly requested or endorsed by the project owner.
- **Proposed baseline:** design suggested during discussion; use as a starting point, not an irrevocable decision.
- **Open:** requires investigation or a later design choice.
- **Superseded:** retained for history after a replacement decision is made.

## D001 — Independent reusable library

**Status:** Established intent.

**Context:** The original project idea was a terminal email client supporting Gmail, Microsoft and other accounts. SQLite was proposed for local persistence and caches. The owner identified the SQL portion as a worthwhile independent project that could serve other SQLite or database-backed applications.

**Decision:** Develop this as a separate library/project. The email client may consume it but must not define its architecture or introduce dependencies into it.

**Consequences:** Domain models, synchronization logic, provider APIs, terminal UI, OAuth and mail-specific behavior stay outside this repository. Independent tests/examples and a public consumer interface matter.

## D002 — Modern C++ as an explicit learning objective

**Status:** Established intent.

**Context:** The owner wants practical experience with C++20/23/26 for professional development and is willing to use experimental toolchains for a personal project. Prior work includes C++17 template-heavy serialization and embedded libraries.

**Decision:** Treat modern language exploration as an important project objective alongside usefulness. Use C++26 static reflection to investigate automatic relational mapping.

**Consequences:** An older-standard implementation or third-party ORM might deliver functionality sooner but would bypass the intended learning exercise. Experimental support must be verified; do not use macro registration as a silent substitute. Older C++ compatibility is not a goal at present.

## D003 — SQLite first, other engines possible

**Status:** Proposed baseline, consistent with the owner's interest in reusable SQLite or other database applications.

**Decision:** Implement only SQLite initially. Distinguish reflection/relational metadata, mapping, SQL dialect, and native driver responsibilities. Consider PostgreSQL later as a practical test of these boundaries.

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

**Status:** Proposed baseline.

**Decision:** Generate supported SQL schema declarations from metadata, but never silently mutate existing tables to match a changed C++ type. Support explicit stable SQL names and later schema validation/versioned migrations.

**Rationale:** C++ entities and physical databases evolve independently. Some consumers use disposable caches; others persist irreplaceable drafts, user data or business records. The library cannot assume all data can be regenerated.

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

## Open design questions

| Topic | Question / decision trigger |
|---|---|
| Project identity | Name, namespace, license, repository and package names require owner selection. `db` is provisional. |
| Compiler | Which verified compiler release, flags and image satisfy M0? Is annotation support sufficient? |
| Error model | Expected-based APIs, exceptions, or a combination? How are native codes and diagnostics represented? |
| Native resource lifetime | How is connection/statement ownership enforced? Which objects can be moved or borrowed? |
| Mapping | How should custom SQL projections map to fields: name, explicit positional contract, or both? |
| Codecs | What customization mechanism and exact conversion policy should be public? |
| Keys | Which generated-key, composite-key and affected-row semantics belong in initial CRUD? |
| Annotations | What vocabulary and defaults give useful metadata without overdesign? |
| Compile-time SQL | Which parts are worth generating at compile time versus runtime? How is descriptor storage represented? |
| Query API | Expression templates, typed builders, projection types, ownership of operands, and SQL NULL behavior. |
| Async / threading | Is an async layer justified by a real consumer? Which executor owns blocking database calls? |
| Migrations | How are schema versions, explicit migration operations, and transactional limits represented? |
| Backend portability | Which shared contracts survive actual implementation against PostgreSQL? |
| Distribution | Test framework, dependency strategy, CI, packaging and public API stability policy. |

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
