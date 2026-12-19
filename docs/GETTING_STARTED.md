# Getting started with refql

Start with Docker and the repository checkout. Run these commands from the
project root in Linux or WSL. GCC 16.2, CMake, Ninja, CTest and the database
development files stay in the images.

```sh
./dev test debug
./dev examples release
```

The first command tests SQLite, the default backend. The second builds and
runs the [examples](../examples/README.md) in a separate tree. To print the
output of the smallest application directly, run

```sh
./dev shell
build/docker/gcc-16.2/examples-release/examples/crud_example
```

The example inserts a note, changes its text and prints the generated key
and final text. Type `exit` to leave the shell.

## Follow one write and read

Open [examples/basic/main.cpp](../examples/basic/main.cpp). It includes
`<refql/sqlite.hpp>` and `<refql/crud.hpp>`. The application supplies this
ordinary C++ record.

```cpp
struct note
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id{};
    std::string text;
};
```

1. Open a connection with `refql::sqlite::connection::open(":memory:")`.
   Inspect the result before using the connection.
2. Call `refql::create_table<note>(db)` once for a fresh database. Use
   `refql::validate_table<note>(db)` for an existing table. Inspect both
   the operation result and the returned report's `valid()` flag.
3. Insert with `refql::insert(db, note{.text = "first draft"})`. The
   returned key identifies the new row. The original object stays unchanged.
4. Pass that key to `refql::find<note>(db, key)`. An empty optional is a
   successful lookup without a matching row. Check [errors](ERRORS.md)
   separately. The loaded note owns its text.
5. The example uses explicit update and erase operations. Group dependent
   writes inside `begin_transaction()` and check `commit()` when atomicity
   matters. An unfinished guard attempts rollback.

For typed filtering and ordering, include `<refql/query.hpp>`. A query
can be built before opening the database.

```cpp
auto drafts = refql::select<note>()
    .where(refql::field<^^note::text> == "first draft")
    .order_by(refql::field<^^note::id>.ascending());
auto rows = refql::execute(db, drafts);
```

The compiler checks the reflected member and operand type. The query owns
the value and binds it when executed. For large reads see [streaming](STREAMING.md)
and [lifetimes](LIFETIMES.md).

## Try PostgreSQL

```sh
./dev postgres test debug
./dev postgres examples release
```

These runs use an isolated PostgreSQL 17 server, terminated automatically.
The example command runs the SQLite examples too, including a
[dual-backend query](../examples/dual_backend/main.cpp). Its PostgreSQL
examples use an explicit transaction and roll it back at the end.
See [PostgreSQL setup](POSTGRES.md#build-and-test) for CLion and connection
options. Compare [types and features](FEATURES.md) before sharing a schema.

## Build from a source checkout

Use the [existing consumer project](../examples/basic/CMakeLists.txt)
as a template. In an application with a local checkout in `vendor/refql`,
the minimal SQLite setup is

```cmake
cmake_minimum_required(VERSION 3.31)
project(notes LANGUAGES CXX)
set(BUILD_TESTING OFF)
add_subdirectory(vendor/refql EXCLUDE_FROM_ALL)
add_executable(notes main.cpp)
target_link_libraries(notes PRIVATE refql::sqlite_mapping)
```

For PostgreSQL set `REFQL_BUILD_POSTGRES` to `ON` before adding the
subdirectory and link `refql::postgres_mapping`. Set `REFQL_BUILD_SQLITE`
to `OFF` for a PostgreSQL-only build. The mapping targets propagate C++26
and `-freflection`. The raw drivers use C++23. Use the same compiler and
standard library for the application and refql. See the [toolchain and
IDE guide](DEVELOPMENT.md) for the verified setup.
