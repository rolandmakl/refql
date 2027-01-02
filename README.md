# refql

**C++20 SQLite and PostgreSQL drivers with C++26 reflected mapping.**

refql uses static reflection to map ordinary C++ records. Declare a key,
build a typed query and pass it to the database connection of your choice.
The same query can [run on both backends](examples/dual_backend/main.cpp).

```cpp
#include <refql/crud.hpp>
#include <refql/query.hpp>

struct book
{
    [[=refql::primary_key{}]] int id;
    std::string title;
};

auto titles_after(auto& db, int last_id)
{
    return refql::execute(db, refql::select<book>()
        .where(refql::field<^^book::id> > last_id)
        .order_by(refql::field<^^book::id>.ascending())
        .project(refql::field<^^book::title>));
}
```

Include the backend header in the calling application. With a matching
table, this function returns `refql::result<std::vector<std::string>>`.
The compiler checks member references and operand types. The database
receives bound runtime values. Applications control transactions and migrations.

## Building and testing

The Docker workflow includes GCC 16.2 with experimental reflection support.
Run from the checkout on Linux or WSL.

| Goal | Common only | SQLite | PostgreSQL |
|---|---|---|---|
| Build a Release archive | `./dev package` | `./dev sqlite package` | `./dev postgres package` |
| Run tests | `./dev test` | `./dev sqlite test` | `./dev postgres test` |
| Test the C++20 driver alone | — | `./dev sqlite test-driver` | `./dev postgres test-driver` |
| Run examples | — | `./dev sqlite examples release` | `./dev postgres examples release` |
| Benchmark | — | `./dev sqlite benchmark` | `./dev postgres benchmark` |
| Benchmark [asynchronous execution](docs/ASYNC.md) | — | `./dev sqlite benchmark-async` | `./dev postgres benchmark-async` |
| Benchmark [allocator-aware materialization](docs/PMR.md) | — | `./dev sqlite benchmark-pmr` | `./dev postgres benchmark-pmr` |
| Benchmark [relationship loading](docs/BENCHMARKS.md#m23-relationship-loading) | — | `./dev sqlite benchmark-relationships` | `./dev postgres benchmark-relationships` |
| Benchmark [computed expressions](docs/BENCHMARKS.md#m25-composable-expressions) | — | `./dev sqlite benchmark-expressions` | `./dev postgres benchmark-expressions` |
| Benchmark [PostgreSQL one-shot writes](docs/BENCHMARKS.md#p8-postgresql-one-shot-writes) | — | — | `./dev postgres benchmark-oneshot` |
| Benchmark [SQL expression trees](docs/BENCHMARKS.md#m27-sql-expression-trees) | — | `./dev sqlite benchmark-ast` | `./dev postgres benchmark-ast` |
| Benchmark [query rendering](docs/benchmarks/m28.md) | — | `./dev sqlite benchmark-renderer` | `./dev postgres benchmark-renderer` |
| Benchmark [conditional upserts](docs/BENCHMARKS.md#m26-conditional-upserts) | — | `./dev sqlite benchmark-upsert` | `./dev postgres benchmark-upsert` |
| Benchmark [CHECK and expression indexes](docs/benchmarks/m30.md) | — | `./dev sqlite benchmark-constraints` | `./dev postgres benchmark-constraints` |
| Benchmark [temporal queries](docs/benchmarks/m31.md) | — | `./dev sqlite benchmark-temporal` | `./dev postgres benchmark-temporal` |
| Benchmark [exact decimals](docs/benchmarks/m32.md) | — | `./dev sqlite benchmark-decimal` | `./dev postgres benchmark-decimal` |
| Benchmark [JSON and JSONB](docs/benchmarks/m33.md) | — | `./dev sqlite benchmark-json` | `./dev postgres benchmark-json` |
| Benchmark synchronous pools | — | `./dev sqlite benchmark-pool` | `./dev postgres benchmark-pool` |

Each backend includes the common code. Omit the backend to work without
a database. PostgreSQL tests, examples and runtime benchmarks use an
isolated, disposable server.
Start with [your first database](docs/GETTING_STARTED.md), the
[executable examples](examples/README.md) and [CLion and Docker setup](docs/DEVELOPMENT.md).

| Backend | Include | C++20 driver | C++26 reflected API |
|---|---|---|---|
| [SQLite](docs/SQLITE.md) | `<refql/sqlite.hpp>` | `refql::sqlite` | `refql::sqlite_mapping` |
| [PostgreSQL](docs/POSTGRES.md) | `<refql/postgres.hpp>` | `refql::postgres` | `refql::postgres_mapping` |

Use the [installation guide](docs/PACKAGING.md) to consume a package in another project.

```cmake
find_package(refql CONFIG REQUIRED COMPONENTS sqlite_mapping)
target_link_libraries(notes PRIVATE refql::sqlite_mapping)
```

## Documentation

- [Connection factories](docs/CONNECTION_FACTORIES.md) and [synchronous connection pools](docs/CONNECTION_POOLS.md)
- [Asynchronous execution, callbacks, coroutines, prepared operations and bounded streams](docs/ASYNC.md)
- [Native SQLite configuration, backups, incremental BLOBs, callbacks and extensions](docs/SQLITE_NATIVE.md)
- [Native PostgreSQL types, schemas, routines, COPY, large objects and pipelines](docs/POSTGRES_NATIVE.md)
- [Composite primary keys, unique constraints and relationships](docs/COMPOSITE_KEYS.md)
- [Bulk lookups](docs/CRUD.md#bulk-lookups) and [typed and dynamic updates and erases](docs/MUTATIONS.md)
- [CTEs, recursive queries and window functions](docs/ANALYTICS.md)
- [Expressions, subqueries, set operations, upserts and RETURNING](docs/RELATIONAL_QUERIES.md)
- [Conditional upserts](docs/RELATIONAL_QUERIES.md#conditional-upserts) using stored and proposed values
- [Running computed queries](docs/RELATIONAL_QUERIES.md#running-computed-queries) and a [catalog search example](examples/expressions/main.cpp)
- [Savepoints, SQL views and schema inspection](docs/RELATIONS.md)
- [Defaults, partial inserts and generated columns](docs/DEFAULTS.md)
- [CHECK constraints, partial indexes and expression indexes](docs/CONSTRAINTS.md)
- [Dates, UTC timestamps, times of day and durations](docs/TEMPORAL.md)
- [Exact decimals, money and rounding](docs/DECIMALS.md)
- [JSON storage, paths, updates and indexes](docs/JSON.md)
- [Parsing and comparing defaults and generated expressions](docs/AST.md)
- [Loading related records](docs/RELATIONSHIP_LOADING.md) with direct, nested and many-to-many includes
- [Filtering and counting related records](docs/RELATIONSHIP_PREDICATES.md) with direct and junction paths
- [Borrowed views](docs/BORROWED_VIEWS.md) for processing text and BLOBs inside a callback
- [Caller-owned PMR results](docs/PMR.md) and [custom allocator-aware codecs](docs/PMR.md#custom-allocator-aware-codecs)
- [Keyset pagination](docs/KEYSET.md) for continuing a typed or dynamic query after a record
- [Prepared SELECTs](docs/PREPARED_SELECT.md) for repeated queries with changing values
- [API guide](docs/API.md) and [query tour](docs/QUERY_TOUR.md)
- [Feature and type matrix](docs/FEATURES.md), [errors](docs/ERRORS.md) and [lifetimes](docs/LIFETIMES.md)
- [Runtime and compilation benchmarks](docs/BENCHMARKS.md) and [optimization results](docs/OPTIMIZATIONS.md)
- [Architecture](ARCHITECTURE.md), [backend dispatch](docs/BACKENDS.md) and [design decisions](docs/DECISIONS.md)
- [Roadmap](ROADMAP.md) and [contributor instructions](AGENTS.md)

The project combines a reusable database library with practical exploration
of modern C++. The API is experimental.

## License

refql is available under the [MIT License](LICENSE).
