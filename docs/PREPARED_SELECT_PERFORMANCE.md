# C4 — Prepared SELECT measurements

Use [prepared SELECTs](PREPARED_SELECT.md) for a recurring filter with a
stable structure. The biggest savings in this fixture occur on small pages.
Preparation has its own cost, especially for a named PostgreSQL statement.

## Workload

The [shared benchmark](../benchmarks/common/prepared.hpp) reads from
100,000 records. Each query filters by a changing lower ID bound and team,
orders by primary key and binds a page limit. Both paths build a fresh
query, bind the operands and decode the results inside the timed loop.
The dynamic case converts the typed query with `.dynamic()`. The prepared
path also checks dynamic structure on every call. The harness verifies
two different sets of values before timing.

Eager queries materialize complete records. The batch case selects ID and
label by persisted name and materializes an owning batch. Streaming consumes
all 20 records and checks exhaustion. These cases measure different kinds
of work. Compare each one with its own one-shot baseline. Prepared timings
exclude the initial prepare and final handle destruction. A separate
`select/prepare_close` case times both together without executing the query.

## Standard suite

The [SQLite](benchmarks/sqlite-c4.md) and [PostgreSQL](benchmarks/postgres-c4.md)
reports contain 192 cases per storage mode, including 17 new SELECT cases.
Each pair below shows **one-shot / prepared** median wall time in
microseconds across three repetitions. The toolchain was GCC 16.2 in
Release mode, SQLite 3.46.1 and PostgreSQL 17.12 over Docker loopback.

| Workload | SQLite memory | SQLite file | PostgreSQL |
|---|---:|---:|---:|
| Typed, 1 row | 5.82 / 1.45 | 7.97 / 3.48 | 100.93 / 84.48 |
| Typed, 20 rows | 20.19 / 14.94 | 25.81 / 19.53 | 132.85 / 112.89 |
| Typed, 1,000 rows | 709.64 / 726.64 | 762.08 / 772.20 | 1350.02 / 1310.67 |
| Dynamic, 1 row | 5.88 / 1.57 | 7.87 / 3.43 | 105.58 / 82.24 |
| Dynamic, 20 rows | 22.23 / 15.27 | 25.46 / 19.02 | 134.56 / 111.97 |
| Dynamic, 1,000 rows | 701.17 / 693.68 | 764.34 / 758.74 | 1451.17 / 1693.71 |
| Batch, 20 rows | 18.90 / 14.34 | 24.17 / 18.97 | 212.06 / 146.23 |
| Stream, 20 rows | 19.74 / 13.89 | 24.60 / 19.27 | 159.32 / 151.52 |
| Prepare + close, µs | 3.71 | 3.86 | 161.56 |

## Interleaved check

A second run restricted to the 17 SELECT cases randomly interleaved
11 repetitions on each storage mode. Values are again **one-shot / prepared**
medians in microseconds. The final row measures the separate setup and
teardown cost.

| Workload | SQLite memory | SQLite file | PostgreSQL |
|---|---:|---:|---:|
| Typed, 1 row | 6.09 / 1.51 | 8.18 / 3.49 | 111.73 / 81.37 |
| Typed, 20 rows | 21.59 / 15.42 | 25.47 / 20.21 | 138.51 / 115.78 |
| Typed, 1,000 rows | 720.69 / 707.34 | 780.49 / 789.44 | 1476.28 / 1367.35 |
| Dynamic, 1 row | 6.18 / 1.64 | 8.72 / 3.62 | 108.92 / 88.62 |
| Dynamic, 20 rows | 21.30 / 15.50 | 26.45 / 19.78 | 133.21 / 113.53 |
| Dynamic, 1,000 rows | 709.29 / 704.91 | 777.04 / 764.06 | 1479.62 / 1364.94 |
| Batch, 20 rows | 19.53 / 14.98 | 25.21 / 19.44 | 129.91 / 111.14 |
| Stream, 20 rows | 20.23 / 14.78 | 25.99 / 19.66 | 146.60 / 114.80 |
| Prepare + close, µs | 3.98 | 3.98 | 152.57 |

## When to prepare

* For a typed one-row query, reuse reduced median time by 75% in memory,
  57% on a SQLite file and 27% on PostgreSQL in the interleaved run.
  For 20 rows the reductions were 29%, 21% and 16%. Dynamic filters,
  runtime projection batches and streams also benefited on small pages.
* For a rough estimate of how many executions pay for one handle, divide
  prepare-and-close time by the per-call saving. For the typed 20-row case
  PostgreSQL took about seven calls in the interleaved run
  (152.57 / 22.73) and nine in the full suite. On SQLite the measured
  setup cost was less than one call's saving. These are estimates from
  warm repeated executions. First-call latency and a remote server can
  change the trade-off.
* For 1,000 rows, fetching and decoding still happen on each call.
  SQLite differences were within 3% in either direction. PostgreSQL's
  dynamic case was slower with reuse in the full suite and faster in
  the interleaved run. Variation was substantial, with a 15% coefficient
  of variation for the interleaved one-shot typed query on PostgreSQL.
  There is no consistent large-page speedup here.

The PostgreSQL benchmark runs `ANALYZE` on the populated entry table
before timing. In a preliminary filtered run without this step the
one-shot typed 1,000-row median was 7.43 ms, compared with 1.27 ms
in the full suite. With statistics collected explicitly the corresponding
medians were 1.48 and 1.35 ms. This keeps fixture setup independent of
background statistics collection. The library issues no such command.

## Reproduction

Run the [benchmark suite](BENCHMARKS.md#running-the-suite) sequentially.
The runtime reports need no compilation benchmarks.

```sh
./dev sqlite benchmark
./dev postgres benchmark
python3 benchmarks/report.py build/docker/sqlite-gcc-16.2/tools --runtime-only
python3 benchmarks/report.py build/docker/postgres-gcc-16.2/tools --runtime-only
```

For the focused check, pass these flags to `bench_sqlite memory`,
`bench_sqlite file` and `bench_postgres server` in the same tools environment.
Use a fresh disposable PostgreSQL database for the server run.

```sh
--benchmark_filter='^select/' --benchmark_min_time=0.02s \
  --benchmark_enable_random_interleaving=true --benchmark_repetitions=11 \
  --benchmark_report_aggregates_only=true
```
