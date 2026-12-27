# refql — Agent instructions

## Read before working

Read `README.md`, `ARCHITECTURE.md`, `ROADMAP.md`, and `docs/DECISIONS.md` before proposing architecture changes or implementing a milestone. These documents transfer the outcome of an earlier ChatGPT design discussion. Do not restart the design process from scratch, and do not silently promote proposed interfaces to immutable requirements.

The repository is the source of truth for actual implementation status. Inspect the current code, build configuration, tests, and working tree before changing anything. When documentation conflicts with tested code, report the discrepancy and reconcile it deliberately rather than rewriting the project to match illustrative snippets.

## Project intent and priorities

The project and public namespace are `refql`; use `include/refql/` for public headers. The project is both a reusable relational database library and a structured learning exercise in modern C++. Both objectives matter. The user is an experienced embedded C++ developer comfortable with C++17, generic programming, compile-time metadata, and explicit resource ownership, and wants practical exposure to newer language features.

- Use C++26 static reflection as the foundation of automatic mapping. Do not replace it with registration macros, Boost.PFR, hand-maintained member tuples, or conventional reflection registries merely to support older compilers.
- Experimental compilers and isolated development environments are explicitly acceptable.
- Make appropriate use of C++20 concepts, ranges, constant evaluation, and C++23 facilities such as `std::expected`, monadic operations, or explicit object parameters when they improve the design. Explore C++26 features where supported. Do not force a feature into production code solely because it is new.
- SQLite is the initial backend. Preserve reasonable backend boundaries, but do not implement PostgreSQL or invent a universal driver before concrete requirements justify it.
- Keep refql standalone and independent of application-specific types and workflows.
- Do not use a third-party ORM as a substitute for the educational core. Prefer mature dependencies for unrelated infrastructure rather than reimplementing SQLite, TLS, or other established systems.

## Working method

1. Identify the current milestone and relevant decisions. If no milestone has started, begin with M0.
2. Explain the immediate objective and any significant proposed interface or trade-off in concrete terms.
3. Implement a small, coherent increment. Prefer a working end-to-end example over scaffolding for future features.
4. Build and test using the pinned toolchain. Verify the syntax and semantics of experimental features with minimal compiler probes before relying on them.
5. Report what changed, how to build/test it, actual test results, limitations, and the next useful step. Never claim a build or test passed if it was not run.
6. Update documentation and the decision log when a significant design choice changes or a milestone is actually completed. Record rationale and consequences, not just a list of changes.

Do not implement subsequent milestones automatically or expand the scope of a task without the user's direction. If an interface choice is unresolved, make small reversible choices when necessary and document them; surface consequential trade-offs for discussion.

## Coding guidelines

- Prefer clear names and straightforward code over template cleverness. Use metaprogramming when it removes real duplication or enforces meaningful invariants.
- Keep compile-time metadata separate from runtime resource management. Reflection machinery should not depend on `sqlite3.h`.
- Use RAII for owning resources and distinguish owning from borrowed types explicitly. Specify move/copy behavior, lifetime, thread-safety, and invalidation rules.
- Use prepared statements and bound runtime values. Static reflection describes entity fields and types, not runtime operands. Never require runtime values to become template arguments.
- Preserve runtime query composition as a first-class capability of the query layer: optional predicates, runtime sort/group fields and variable-length inputs. Do not design a compile-time-only DSL that makes ordinary application filters impossible. Separate static and dynamic builders are a proposed baseline, not a requirement to duplicate infrastructure.
- Resolve runtime field choices against reflected persisted-field metadata; reject unknown, transient or out-of-scope fields. Quote identifiers with dialect rules; identifiers, operators and sort directions are not value placeholders. Never interpolate untrusted SQL fragments.
- Preserve compile-time operand and ownership checks for statically identified fields even when adding them to a dynamic builder. Use explicit runtime validation where types or structure are selected at runtime.
- Define ownership of bound operands (own by default; borrowing explicit), deterministic placeholder order, AND/OR precedence, NULL behavior, and empty `IN` semantics. No I/O during query construction.
- Grouped queries need explicit grouping keys and aggregates/projections; do not decode a grouped `SELECT *` into full entities. Define a stable result contract for runtime-selected fields whose types differ (e.g. variant/dynamic key, or a constrained typed projection).
- Do not silently coerce invalid, overflowing, or incompatible database values. Define and test NULL semantics, conversions, and error propagation.
- Do not introduce hidden I/O, implicit transactions, automatic retries, global mutable state, or unbounded caches without a justified and documented contract.
- Avoid an absolute no-heap rule: this is a desktop/server library, not MCU firmware. Use allocations deliberately and optimize based on evidence.
- Review new and changed hot paths for branch prediction, especially per-row, per-field and per-parameter loops. Use `REFQL_UNLIKELY` for exceptional failures or `REFQL_LIKELY` for a consistently dominant success path. Apply only one hint per branch using `<refql/refql.hpp>`. Leave data-dependent choices such as NULLs, empty results and query shapes unhinted.
- Preserve raw SQL and backend-native capabilities. Avoid a lowest-common-denominator API.
- Use the existing style if one is established. Until then, prefer `snake_case` for library APIs and conventional C++ formatting; exact conventions remain provisional.

## Testing and toolchain

- Maintain reproducible compiler and dependency configuration. Pin a working compiler/container version once verified.
- Before retaining branch hints, benchmark against the same code without the proposed hints on each affected backend. Check both the hot path and the surrounding operation. Preserve all validation and diagnostics. See [D071](docs/DECISIONS.md#d071--branch-hints-on-decoding-and-binding-failures) and the [branch hint measurements](docs/BRANCH_HINTS.md).
- Keep minimal feature probes for reflection, expansion statements, annotations, and any other experimental feature used. Do not infer support from a standard mode or compiler version alone.
- Check actual feature-test macros, documented flags, and compile/runtime behavior when available. Distinguish language support from standard-library support.
- Prefer automated tests and small examples. Test success and failure paths, lifetime behavior, NULLs, type conversion, and rollback. Use temporary files for persistence/reopening and in-memory SQLite for suitable unit/integration tests.
- For compile-time constraints, add positive and negative compilation tests where practical. For dynamic queries, test conditional predicates, runtime values and field selection, invalid identifiers/types, injection-like input, parameter lifetime/order, and grouped result shapes. Compare results with equivalent hand-written SQL.
- Do not introduce CI platforms, dependency managers, or test frameworks solely for their own sake; select and document them as needed.

## Teaching and collaboration

When introducing a modern C++ feature that is central to a change, explain briefly:

- What the feature does, with a small example when useful.
- Why it fits this problem and how it differs from a C++17-style solution.
- What is evaluated at compile time versus runtime, including costs and lifetimes where relevant.
- What compiler limitations or alternative designs exist.

Avoid turning every change into a language tutorial. The user wants to understand and participate in design, not just receive generated code or be shielded from implementation details.

## Repository hygiene

Do not overwrite user changes or commit/push without instructions. Keep unrelated refactors separate. Do not add credentials or machine-specific paths to the repository. Do not claim compatibility with databases or compiler versions that have not been tested.

## Initial task

If starting from these documents alone, the first task is M0: verify a working C++26 reflection toolchain, set up a minimal reproducible CMake build, and prove field visitation in a small standalone test. Do not start the ORM implementation until that foundation is verified.
