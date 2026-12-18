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

SQLite is the default backend. [PostgreSQL 17](docs/POSTGRES.md) is optional. Both use the same reflected entities, schema and CRUD operations, query builders and result sets. Applications can build either backend independently or link both.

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
Build a query independently of a connection. M7 adds projections and
[lazy result sets](docs/STREAMING.md). Use `refql::execute(db, query)` to
collect a vector or `refql::stream(db, query)` to read incrementally.
Link the same `refql::sqlite_mapping` target.

M8a.1 adds [relationship descriptors and qualified sources](docs/SOURCES.md).
Inspect a foreign key at compile time with `relationship<^^T::member>`
and qualify fields with `source<T, Role>` in typed and dynamic queries.
M8a.2 adds [foreign-key joins](docs/JOINS.md) and inline roles with
`refql::tag<>` from `<refql/tag.hpp>`. M8a.3 adds [named output and runtime
field selection for joins](docs/JOINED_QUERIES.md). M8b.1 adds
[ungrouped aggregates](docs/AGGREGATES.md) to typed and dynamic queries.
M8b.2 adds [typed grouping, HAVING and aggregate ordering](docs/GROUPING.md).
M8b.3 adds [runtime grouping keys and grouped joins](docs/DYNAMIC_GROUPING.md).

M9 adds [schema inspection and maintenance utilities](docs/MAINTENANCE.md).
Use `refql::validate_schema<Book, Author>(db)` to check several tables and
`refql::sqlite::check_foreign_keys(db)` to scan stored relationships.
SQLite transactions support deferred, immediate and exclusive modes.
The [catalog example](examples/maintenance/) keeps versioning, migration
SQL and cache replacement in the application.

M10 adds the [PostgreSQL backend](docs/POSTGRES.md) with a C++23 libpq
driver and C++26 reflected operations. Include `<refql/postgres.hpp>` and
link `refql::postgres_mapping`. The [same query](tests/postgres/both.cpp)
can run against SQLite and PostgreSQL in one program. Rebuild consumers
for the new `refql::error::sqlstate` field.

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
backend operation and return complete records by default. See the [working example
and runtime comparison API](docs/DYNAMIC.md).

#### Typed projections

Both builders accept a [typed projection](docs/PROJECTIONS.md) as the final
step. Reuse a base query to select a single value, a tuple or a named record.

```cpp
struct UserSummary
{
    std::string username;
    std::optional<int> age;
};

auto base = refql::select<User>().order_by(refql::field<^^User::id>.ascending());
auto names = base.project(refql::field<^^User::username>);
auto pairs = base.project(refql::field<^^User::username>, refql::field<^^User::age>);
auto summaries = refql::execute(database, base.project<UserSummary>());
```

The last line returns `refql::result<std::vector<UserSummary>>`. SQLite
selects only `username` and `age`. Reflection verifies the persisted names
and exact types of the output members, including optionality.

#### Runtime-selected projections

When the caller chooses columns, resolve each persisted name first. Either
builder accepts individual selectors or a range of them.

```cpp
auto column = refql::dynamic_field<User>::resolve(requested_name);
if (!column)
    return std::unexpected(column.error());
auto query = refql::select<User>().project(*column);
if (!query)
    return std::unexpected(query.error());
auto rows = refql::execute(database, *query);
```

Even a single runtime field produces a `dynamic_row<User>`. Read a field
by its typed member or its selector, or iterate the selected values in
request order. See [runtime-selected projections](docs/DYNAMIC_PROJECTIONS.md)
for a working example and the distinction between an omitted field and NULL.

#### Lazy result sets

Pass any of the queries above to `stream` to read rows one at a time.
Check opening and iteration separately.

```cpp
auto rows = refql::stream(database, refql::select<User>()
    .order_by(refql::field<^^User::id>.ascending())
    .project(refql::field<^^User::username>));
if (!rows)
    return std::unexpected(rows.error());

for (const auto& username : *rows) {
    if (!username)
        return std::unexpected(username.error());
    process(*username);
}
```

The move-only result set is a single-pass C++20 input range. Use
`rows->next()` for explicit stepping and `rows->close()` to release a
cursor early and check cleanup. See [streaming](docs/STREAMING.md) for
ownership, invalidation and error handling.

#### Qualified sources

A role type identifies one occurrence of an entity. Include `<refql/tag.hpp>`
for inline roles. Both builders accept a source token.
A qualified column keeps that role through filters, ordering,
projection and conversion to a dynamic builder.

```cpp
constexpr auto account = refql::source<User, refql::tag<>>;
auto id = account.column<^^User::id>();
auto username = account.column<^^User::username>();
auto query = refql::select(account).where(id > 0).project(username);
auto names = refql::execute(database, query);
```

[Relationship descriptors and query scopes](docs/SOURCES.md) expose the
endpoints of existing foreign keys and check source identity at compile
time. Each use of `tag<>` supplies a fresh role. Keep the token to reuse it.

#### Foreign-key joins

For an employee whose optional `manager_id` references `Employee::id`,
a self-join can return every employee and their manager's name.

```cpp
constexpr auto staff = refql::source<Employee, refql::tag<>>;
constexpr auto manager = refql::source<Employee, refql::tag<>>;
auto query = refql::select(staff)
    .left_join(manager, staff.column<^^Employee::manager_id>())
    .project(staff.column<^^Employee::name>(), manager.column<^^Employee::name>());
auto rows = refql::execute(database, query);
```

With a required string name, the result row is
`std::tuple<std::string, std::optional<std::string>>`. See the
[complete example](docs/JOINS.md) for reverse joins, NULL tests and
typed projection rules.

#### Named joined results

Match fields explicitly when both sources expose a column called `name`.
The compiler checks that every persisted result member receives a value
of its exact type, including the manager's optional name.

```cpp
struct Report {
    std::string employee_name;
    std::optional<std::string> manager_name;
};

auto base = refql::select(staff)
    .left_join(manager, staff.column<^^Employee::manager_id>())
    .dynamic();
auto reports = base.project<Report>(
    refql::into<^^Report::employee_name>(staff.column<^^Employee::name>()),
    refql::into<^^Report::manager_name>(manager.column<^^Employee::name>()));
auto results = refql::stream(database, reports);
```

Use `base.resolve(manager, "name")` for a checked runtime field.
See [joined queries](docs/JOINED_QUERIES.md) for conditional filters,
runtime ordering and projections.

#### Aggregate projections

Count all users, count users with a known age and compute their mean age
in one query.

```cpp
auto age = refql::field<^^User::age>;
auto summary = refql::select<User>()
    .project(refql::count(), refql::count(age), refql::avg(age));
auto rows = refql::execute(database, summary);
```

The result contains one tuple with two `std::int64_t` counts and an
`std::optional<double>` mean. If the table is empty, both counts are zero
and the mean is empty. See [aggregate projections](docs/AGGREGATES.md)
for extrema, sums, named results, NULLs and overflow.

To list ages shared by at least two users, group by the optional age and
filter the counts. Users with an unknown age form one group.

```cpp
auto age = refql::field<^^User::age>;
auto by_age = refql::select<User>()
    .group_by(age)
    .having(refql::count() >= 2)
    .order_by(refql::count().descending(), age.ascending())
    .project(age, refql::count());
auto groups = refql::execute(database, by_age);
```

The [grouped query](docs/GROUPING.md) returns one tuple per qualifying
age. Every bare field in the projection, HAVING and ordering must be a key.

When the field name comes from the caller, resolve it against the input
query. For example, `column_name` could be `"age"` or `"name"`.

```cpp
auto input = refql::select<User>();
if (auto key = input.resolve(column_name)) {
    if (auto groups = input.group_by(*key)) {
        auto query = groups->order_by(key->ascending())
            .project(refql::group_keys, refql::count());
        auto rows = refql::execute(database, query);
    }
}
```

Each result contains a dynamic key row and a signed 64-bit count.
The [runtime grouping example](docs/DYNAMIC_GROUPING.md) also shows
how to count children while keeping parents with no matches.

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

Initial scope includes RAII connection and statement wrappers, value codecs, reflected record mapping, annotation-driven schema generation, CRUD, typed and dynamic queries, runtime field selection, projections and lazy result sets. M8a adds typed sources, foreign-key joins, named results and runtime composition. M8b adds aggregates, typed and runtime grouping keys, HAVING and grouped joins. M9 adds explicit maintenance utilities. M10 adds PostgreSQL. See [ROADMAP.md](ROADMAP.md) for milestones and acceptance criteria.

Out of scope for the initial library: implementing a SQL engine, a GUI, distributed transactions, an implicit object identity map, lazy-loading proxies, migration management, and support for every database engine.

## Documentation

- [AGENTS.md](AGENTS.md): instructions for Codex and other coding agents.
- [ARCHITECTURE.md](ARCHITECTURE.md): component boundaries and proposed technical contracts.
- [ROADMAP.md](ROADMAP.md): incremental implementation and acceptance criteria.
- [docs/DECISIONS.md](docs/DECISIONS.md): established project intent, proposed decisions, rationale, and unresolved questions.

## Building and testing

The Dockerfile installs SQLite development files alongside the pinned GCC
toolchain. Run `./dev image` once if upgrading an M0 image. Native builds
using the default backend need SQLite 3.37 or newer and its headers discoverable by CMake.
With `BUILD_TESTING=OFF`, the default build compiles
the driver, CRUD and query overloads. Linking `refql::sqlite_mapping` also builds
the schema generator and inspector.

Run `./dev test debug` for SQLite or `./dev postgres test debug` for both
backends with a disposable PostgreSQL 17.12 server. The PostgreSQL workflow
uses its own image and build tree. See [PostgreSQL setup](docs/POSTGRES.md#build-and-test)
for CLion, CMake options and integration test configuration.

### CLion

Use the local Docker toolchain with image `refql-dev:16.2`, Ninja and separate
CMake profiles in `build/clion/debug` and `build/clion/release`. Enable
`BUILD_TESTING` and reload CMake after changing the image. Use the SQLite
test targets under `tests/sqlite` to exercise the driver, `tests/mapping` for record mapping and `tests/schema` for DDL, foreign keys, validation and maintenance examples. The `tests/crud` targets cover SQLite CRUD, independent dispatch and the example. The `tests/query` targets cover typed and dynamic expressions, negative compilation, projections, SQLite streaming and independent eager and cursor backends.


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

### Verified toolchain probes

The feature probes passed on Linux amd64 with GCC 16.2.0 and its bundled libstdc++,
CMake/CTest 3.31.6 and Ninja 1.12.1. The Dockerfile pins the compiler image by
digest. Debian package versions for CMake and Ninja may change on a fresh build.

| Probe | Verified behavior | Observed feature macros |
|---|---|---|
| [Field visitor](tests/cpp/field_visitor.cpp) | Enumerate members, retain metadata with `std::define_static_array`, expand in order, read names and mutate an integer and a string via splicing | `__cpp_impl_reflection=202603`, `__cpp_expansion_statements=202506` |
| [Annotations](tests/cpp/annotations.cpp) | Attach a typed member annotation with `[[=tag{42}]]` and extract its value at compile time | Covered by a compile-time assertion |
| [Standard library](tests/cpp/expected.cpp) | `std::expected::and_then` on success and failure without reflection enabled | `__cpp_lib_expected=202211` |
| [C++23 generator](tests/cpp/generator.cpp) | Lazy suspension, single-pass iteration and early exit | `__cpp_impl_coroutine=201902`, `__cpp_lib_generator=202207` |

M10 was tested with SQLite 3.46.1 and PostgreSQL 17.12 (libpq 17.12) in the GCC 16.2 workflow. SQLite and libpq packages follow Debian and may change on image rebuild.
