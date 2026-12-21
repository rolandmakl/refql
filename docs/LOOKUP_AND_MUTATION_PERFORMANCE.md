# Bulk lookups and filtered writes

The largest gain came from replacing 256 PostgreSQL round trips with
one prepared lookup. In-memory SQLite has no network round trip to save.
There, preparing the grouped statement on every call cost more than a
loop over an existing single-key statement.

Tables show **median milliseconds per operation**, as run 1 / run 2.
Each run used a fresh server and 11 randomly interleaved repetitions
per case. Speedups compare the two medians within each run. These are
local observations, especially for writes. For example, the PostgreSQL
bulk update median varied from 43 to 79 ms between runs.

## B8 — 256 input keys

| Storage | Prepared find loop | One-shot find_many | Prepared find_many | Loop / prepared batch |
|---|---:|---:|---:|---:|
| SQLite memory | 0.379 / 0.331 | 0.471 / 0.423 | 0.281 / 0.290 | 1.35× / 1.14× |
| SQLite file | 1.233 / 1.126 | 0.748 / 0.689 | 0.572 / 0.596 | 2.16× / 1.89× |
| PostgreSQL | 16.705 / 14.161 | 1.307 / 1.277 | 0.714 / 0.791 | 23.38× / 17.90× |

The [fixture](../benchmarks/common/changes.hpp) looks up unsorted keys,
including a duplicate and a miss, and checks every slot outside timing.
All paths materialize the same vector of owning optionals. Prepared
cases exclude preparation. One-shot includes setup and disposal.
[`batch_size{}`](CRUD.md#bulk-lookups) runs two groups of 128 on SQLite
and one group of 256 on PostgreSQL. Each repetition averages five calls.
The table is stable and lookups run without an explicit transaction.

## B9 — 10,000 rows per transaction

| Storage | Prepared update_many | UPDATE with WHERE | Prepared erase_many | DELETE with WHERE |
|---|---:|---:|---:|---:|
| SQLite memory | 9.639 / 9.540 | 4.550 / 4.505 | 5.369 / 5.242 | 2.770 / 2.757 |
| SQLite file | 16.545 / 16.820 | 12.313 / 11.496 | 11.978 / 12.423 | 9.293 / 9.040 |
| PostgreSQL | 78.758 / 43.151 | 23.681 / 26.254 | 10.251 / 11.227 | 5.767 / 5.202 |

Both updates assign the same string to every row. Both erases delete
the same rows. The [B6](BULK_WRITE_PERFORMANCE.md) cases use prepared
plans and prebuilt inputs with distinct keys. The [B9](MUTATIONS.md)
cases build and execute one typed statement using `id <= 10000`. Timing
includes beginning the transaction, execution, checking the affected count
and committing. Loading the table, checking stored rows and cleanup run
outside timing. Each repetition measures one transaction.

Use B9 when the database can identify the rows and apply a shared
change. The comparison does not extend to different values per key,
arbitrary sparse key sets, or queries with materially different filters.
Runtime-selected predicates and prepared B9 queries have correctness
coverage but were outside this timing comparison.

## Reproduction

GCC 16.2, Release, Google Benchmark 1.9.1, SQLite 3.46.1 with synchronous
level 2 and memory or delete journaling, and PostgreSQL 17.12 with libpq
17.12 over local TCP. Follow the [build and database instructions](BENCHMARKS.md#running-the-suite)
and run the following in the build directory with a disposable benchmark
database configured for PostgreSQL.

```sh
filter='^changes/(find/|update/(predicate|uniform)/|erase/(predicate|reuse)/10000)'
set -- --benchmark_filter="$filter" --benchmark_enable_random_interleaving=true \
       --benchmark_repetitions=11 --benchmark_report_aggregates_only=true
benchmarks/bench_sqlite memory "$@"
benchmarks/bench_sqlite file "$@"
benchmarks/bench_postgres server "$@"
```
