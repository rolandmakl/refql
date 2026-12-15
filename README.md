# refql

**A reflection-driven relational database library for modern C++.**

Static reflection. Native types. Relational data.

The project and public C++ namespace are named `refql`. The license and distribution conventions remain undecided.

## Motivation

refql is a standalone modern C++ library for working with relational databases. It uses static reflection to map ordinary C++ types to database tables and rows.

The project has two equally important objectives:

1. Produce a practical, maintainable database library that other C++ applications can consume.
2. Develop hands-on proficiency with C++20, C++23, and particularly C++26, using real engineering problems rather than isolated language exercises.

The educational objective is deliberate: implementing some mechanisms ourselves is desirable even where existing libraries provide comparable functionality. This does not imply reimplementing a database engine or avoiding mature infrastructure dependencies.

## Vision

Use C++26 static reflection to bridge ordinary C++ types and relational database schemas, providing automatic object mapping, annotation-driven schema generation, and optional type-safe SQL construction, including runtime query composition. Retain the ability to write SQL directly and make database interactions explicit.

SQLite is the initial and only required backend. The design should allow future backends, such as PostgreSQL, without imposing a premature universal database abstraction. A second backend is a later architectural validation exercise, not a prerequisite for the first useful release.

## Available now

M1 provides a compiled C++23 SQLite driver. Link `refql::sqlite` and include
`<refql/sqlite.hpp>` for explicit connections, prepared statements, checked
row access and transactions. See the [working example and API contracts](docs/SQLITE.md).
M2 adds [checked SQLite value codecs](docs/CODECS.md) for binding and reading
owning values, optional fields and custom types.

M3 adds [reflected record mapping](docs/MAPPING.md). Link `refql::sqlite_mapping`
and include `<refql/sqlite/mapping.hpp>` to bind a record to a prepared statement
and read an owning record from a row. Bind parameters follow declaration order.
Result columns match persisted names, so SQL aliases and reordered projections work.
For member visitation alone, use `refql::reflection` and
`<refql/reflection/record.hpp>`.

M4 adds [annotation-driven SQLite schema generation](docs/SCHEMA.md) on the
same mapping target. Include `<refql/sqlite/schema.hpp>`. Inspect the statements
with `refql::sqlite::schema_sql<T>()` or execute them with
`refql::sqlite::create_table<T>(db)`. Mapping uses the annotated column names
and skips transient fields.

M4.1 adds [foreign keys](docs/SCHEMA.md#foreign-keys) that refer to reflected
members. Every new SQLite connection enables enforcement, including raw SQL.
M4.2 adds [read-only schema validation](docs/VALIDATION.md). Call
`refql::sqlite::validate_table<T>(db)` to check an existing table and inspect
the differences before using it.

M5 adds [automatic CRUD](docs/CRUD.md) with caller-supplied and generated
keys. Include `<refql/crud.hpp>` and `<refql/sqlite.hpp>`, and link
`refql::sqlite_mapping`. The [standalone application](examples/basic/)
demonstrates all five operations. [Backend dispatch](docs/BACKENDS.md)
uses argument-dependent lookup (ADL) to select compiled overloads.

M6 adds [typed SELECT queries](docs/QUERY.md) and [dynamic queries](docs/DYNAMIC.md)
via `<refql/query.hpp>`.
Build a query independently of a connection and run it with
`refql::execute(db, query)`. Link the same `refql::sqlite_mapping` target.

## Using refql

The entity below opts into a generated key.

```cpp
struct [[=refql::table{"users"}]] User
{
    [[=refql::primary_key{.generated = true}]]
    std::int64_t id{};

    [[=refql::unique{}]]
    std::string username;

    std::string name;
    std::optional<int> age;
    std::chrono::sys_seconds created_at;
};
```

A database can be used through three complementary abstraction levels:

### 1. Explicit SQL and RAII resources

```cpp
auto stmt = database.prepare("SELECT name FROM users WHERE id = ?");
// Bind parameters and step through results explicitly.
```

### 2. Reflected object mapping and CRUD

```cpp
// With an open connection and an existing users table
User user{.username = "ada", .name = "Ada"};
auto id = refql::insert(database, user);
if (id) {
    auto found = refql::find<User>(database, *id);
    // Check found for errors and *found for a matching record.
}
```

### 3. Optional type-safe query construction

```cpp
using refql::field;
int minimum_age = 18; // May come from runtime input.

auto query = refql::select<User>()
    .where(field<^^User::age> >= minimum_age &&
           field<^^User::name> != "John")
    .order_by(field<^^User::created_at>.descending())
    .limit(10);

auto users = refql::execute(database, query);
```

The compiler checks field ownership and operand compatibility. The query owns
its operands. SQLite binds the values during execution and returns a
`refql::result<std::vector<User>>`. See the [complete example](docs/QUERY.md).

#### Dynamic composition and runtime fields

Use a dynamic builder when the set of clauses depends on user input.
Named builders update in place. The compiler still checks typed fields.

```cpp
auto query = refql::dynamic_select<User>();
if (minimum_age_filter)
    query.where(refql::field<^^User::age> >= *minimum_age_filter);
if (selected_names)
    query.where(refql::field<^^User::name>.in(*selected_names));

auto sort = refql::dynamic_field<User>::resolve(sort_by);
if (!sort)
    return std::unexpected(sort.error());
query.order_by(sort->descending());
auto users = refql::execute(database, query);
```

Lookups use exact persisted column names. Repeated filters combine with AND.
An empty list matches no rows. Call `.dynamic()` on a typed query to keep
its existing filters, sorting and pagination. Both builders use the same
backend operation and return complete records. See the [working example
and runtime comparison API](docs/DYNAMIC.md).

## Design principles

- Use compile-time information wherever available without restricting runtime decisions: values, conditional predicates, sorting and grouping must not require compile-time inputs.
- Static reflection is a foundational feature, not an optional optimization or a macro-based substitute.
- Persisted entities should not require a base class, registration macros, or a runtime metadata registry.
- C++ types describe object mapping; they do not automatically replace the live database schema or its migration history.
- Keep resource ownership, execution, transactions, error handling, and expensive operations visible.
- Provide raw SQL as a first-class escape hatch at every relevant abstraction level.
- Prefer compile-time polymorphism when the choice is genuinely static; use runtime polymorphism only when it solves a real problem.
- Avoid needless allocations, intermediate representations, and hidden database operations. Measure before claiming performance advantages.
- Keep backend-specific functionality accessible instead of reducing every database to the lowest common denominator.
- Build the smallest working vertical slice first, then grow from concrete requirements.

## Technology direction

- C++26 (including C++20 and C++23 facilities where appropriate).
- GCC 16.2.0 with `-std=c++26` and `-freflection` for reflection targets.
- CMake, SQLite's native C API, automated tests, and a Docker-based Linux development environment usable from WSL.
- Templates/headers for compile-time machinery; compiled implementation files are welcome for non-template resource wrappers.

C++ modules, asynchronous database access, sender/receiver execution, and additional database engines are potential learning opportunities, not baseline requirements. Compiler and standard-library support must be checked independently for each feature.

## Scope

Initial scope includes RAII connection and statement wrappers, value codecs, reflected record mapping, annotation-driven schema generation, CRUD, typed and dynamic queries, and runtime field selection. Grouping is planned for M8. See [ROADMAP.md](ROADMAP.md) for milestones and acceptance criteria.

Out of scope for the initial library: implementing a SQL engine, a GUI, distributed transactions, an implicit object identity map, lazy-loading proxies, automatic destructive schema migrations, and support for every database engine.

## Documentation

- [AGENTS.md](AGENTS.md): instructions for Codex and other coding agents.
- [ARCHITECTURE.md](ARCHITECTURE.md): component boundaries and proposed technical contracts.
- [ROADMAP.md](ROADMAP.md): incremental implementation and acceptance criteria.
- [docs/DECISIONS.md](docs/DECISIONS.md): established project intent, proposed decisions, rationale, and unresolved questions.

## Building and testing

The Dockerfile installs SQLite development files alongside the pinned GCC
toolchain. Run `./dev image` once if upgrading an M0 image. Native builds
need SQLite 3.37 or newer and its headers discoverable by CMake.
With `BUILD_TESTING=OFF`, the default build compiles
the driver, CRUD and query overloads. Linking `refql::sqlite_mapping` also builds
the schema generator and inspector.

### CLion

Use the local Docker toolchain with image `refql-dev:16.2`, Ninja and separate
CMake profiles in `build/clion/debug` and `build/clion/release`. Enable
`BUILD_TESTING` and reload CMake after changing the image. Use the SQLite
test targets under `tests/sqlite` to exercise the driver, `tests/mapping` for record mapping and `tests/schema` for DDL, foreign keys, validation and diagnostics. The `tests/crud` targets cover SQLite CRUD, independent dispatch and the example. The `tests/query` targets cover typed and dynamic expressions, negative compilation, SQLite execution and an independent range backend.


### VS Code on Linux or WSL

Open this checkout directly in Linux or WSL with Docker running (`code .`).
If moving from the old Dev Container, open the repository in a WSL window.
Use **Developer: Reload Window** if it was already open. The C/C++ extension
(`ms-vscode.cpptools`) runs in WSL. GCC, CMake, Ninja, CTest and GDB run in
short-lived Docker containers. The Dev Containers extension is optional.

| Action | VS Code | Terminal |
|---|---|---|
| Build Debug | **Ctrl+Shift+B** | `./dev build` |
| Build and test Debug | **Tasks: Run Test Task** → **refql: test** | `./dev test` |
| Build and test Release | **Tasks: Run Task** → **refql: test release** | `./dev test release` |
| Reconfigure Debug | **Tasks: Run Task** → **refql: configure** | `./dev configure` |
| Clean Debug targets | **Tasks: Run Task** → **refql: clean** | `./dev clean` |

Use the **refql** tasks for this project. The CMake Tools extension's own build
button invokes the host compiler. Automatic host configuration is disabled in this
workspace. To debug, set a breakpoint in `tests/cpp/field_visitor.cpp`, press **F5**,
choose **refql (Docker GDB)** and select `field_visitor`.

The first build creates the Docker image if missing and copies the matching
libstdc++ headers into the ignored build directory for editor navigation.
IntelliSense may flag experimental reflection syntax that GCC accepts.
Use the build output to check compiler diagnostics.

### Docker workflow

Run `./dev image` after Dockerfile changes. Use `./dev shell` to run the underlying
commands interactively in the toolchain image.

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug -V
```

The helper mounts the source tree read-only at the same absolute path as on
the host. Only `build/docker/gcc-16.2/` is writable in the checkout. Its
`debug/` and `release/` caches persist across runs. Native presets use
`build/debug/` and `build/release/` instead. The old `build/gcc-16.2/`
directory is unused. No host compiler installation is required.

### Verified M0 results

All three tests passed on Linux amd64 with GCC 16.2.0 and its bundled libstdc++,
CMake/CTest 3.31.6 and Ninja 1.12.1. The Dockerfile pins the compiler image by
digest. Debian package versions for CMake and Ninja may change on a fresh build.

| Probe | Verified behavior | Observed feature macros |
|---|---|---|
| [Field visitor](tests/cpp/field_visitor.cpp) | Enumerate members, retain metadata with `std::define_static_array`, expand in order, read names and mutate an integer and a string via splicing | `__cpp_impl_reflection=202603`, `__cpp_expansion_statements=202506` |
| [Annotations](tests/cpp/annotations.cpp) | Attach a typed member annotation with `[[=tag{42}]]` and extract its value at compile time | Covered by a compile-time assertion |
| [Standard library](tests/cpp/expected.cpp) | `std::expected::and_then` on success and failure without reflection enabled | `__cpp_lib_expected=202211` |

M1 through M6b were tested with SQLite 3.46.1 in the GCC 16.2 image. The SQLite package follows the Debian repository and may change on image rebuild.
