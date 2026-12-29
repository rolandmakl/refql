# Executable examples

Run `./dev sqlite examples release` for SQLite or `./dev postgres examples release`
for PostgreSQL. Use `debug` for debugging. Docker creates a separate
build tree under the selected prefix, for example
`build/docker/postgres-gcc-16.2/examples-release/examples/`.

| Source | What to look for |
|---|---|
| [Basic](basic/main.cpp) | Explicit result propagation with a generated key, SQLite |
| [Raw SQL](raw_sql/main.cpp) | Driver-only C++20 parameter and result handling |
| [Mapping](mapping/main.cpp) | Bind a record, read columns in a different order, skip a transient field |
| [CRUD](crud/main.cpp) | Validate a table, insert, find, update, list and erase |
| [Dynamic filters](dynamic_queries/main.cpp) | Optional filters and a validated runtime sort field |
| [Computed expressions](expressions/main.cpp) | Prepare a typed or runtime-selected catalog search and return a calculated label after an edit |
| [Projections](projections/main.cpp) | Typed records and runtime-selected output |
| [Streaming](streaming/main.cpp) | Explicit stepping, early close and checked range iteration |
| [Relationships](relationships/main.cpp) | A left join preserving books without a shelf |
| [Reporting](reporting/main.cpp) | Group by shelf and filter counts with HAVING |
| [Custom codec](custom_codec/main.cpp) | Store a checked rating through a backend-specific integer codec |
| [Maintenance](maintenance/main.cpp) | Application-owned upgrades and cache replacement, SQLite |
| [Dual backend](dual_backend/main.cpp) | Execute a single query with both connection types |

The [shared runner](common.hpp) opens a database and rolls back an explicit
transaction after the example. It turns unexpected failures into exceptions
at the application boundary. [Catalog setup](catalog.hpp) supplies the same
books and shelves on both backends.

To include the dual-backend example, configure CMake with both database
development libraries available and set `REFQL_BUILD_SQLITE=ON`,
`REFQL_BUILD_POSTGRES=ON` and `REFQL_BUILD_EXAMPLES=ON`.

For an existing CLion profile enable `REFQL_BUILD_EXAMPLES` and
`BUILD_TESTING`. Run targets such as `example_sqlite_streaming` or
`example_postgres_streaming`, or build `refql_examples` and run
`ctest -L examples --output-on-failure` in the build tree. Direct PostgreSQL
runs need `REFQL_EXAMPLE_POSTGRES` pointing to an empty disposable database.
CTest marks them skipped without it. The Docker helper sets it automatically.
Use `ctest -L examples -V` to see output.
