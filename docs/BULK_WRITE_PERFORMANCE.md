# Bulk updates, erases and PostgreSQL imports

PostgreSQL benefited most from sending fewer statements. At 10,000 rows,
prepared bulk updates took 36.1 ms and erases took 10.0 ms, down from
527.0 and 486.0 ms for prepared single-row loops. SQLite bulk performance
was close to the same loop. For PostgreSQL imports, binary COPY was most
useful on wide records and large batches.

All tables show **median milliseconds per committed batch** across nine
randomly interleaved repetitions. Ratios divide the reference median by
the new median. Values above 1 indicate a faster bulk or COPY operation.

## B6 — Bulk changes

The [changes fixture](../benchmarks/common/changes.hpp) preloads the
target, then measures a loop of prepared single-row operations against
[bulk changes](CRUD.md#bulk-updates-and-erases) with `batch_size{}`.
One-shot timing includes plan construction and disposal. Reuse prepares
outside timing. Each update writes a string specific to its integer key.
Keys are distinct and increasing, so the bulk duplicate check needs no
sorting. Other orders can increase the cost of checking keys.

### PostgreSQL

| Operation | Rows | Prepared loop | Bulk once | Bulk reuse | Loop / reuse |
|---|---:|---:|---:|---:|---:|
| Update | 100 | 7.204 | 2.154 | 1.926 | 3.74× |
| Update | 1,000 | 53.739 | 7.100 | 5.311 | 10.12× |
| Update | 10,000 | 527.043 | 37.186 | 36.112 | 14.59× |
| Erase | 100 | 6.696 | 1.618 | 1.451 | 4.61× |
| Erase | 1,000 | 46.522 | 2.479 | 2.104 | 22.11× |
| Erase | 10,000 | 485.995 | 9.807 | 10.006 | 48.57× |

### SQLite in memory

| Operation | Rows | Prepared loop | Bulk once | Bulk reuse | Loop / reuse |
|---|---:|---:|---:|---:|---:|
| Update | 100 | 0.063 | 0.068 | 0.059 | 1.06× |
| Update | 1,000 | 0.926 | 0.920 | 0.907 | 1.02× |
| Update | 10,000 | 9.107 | 9.814 | 9.379 | 0.97× |
| Erase | 100 | 0.039 | 0.045 | 0.039 | 1.00× |
| Erase | 1,000 | 0.493 | 0.505 | 0.478 | 1.03× |
| Erase | 10,000 | 5.298 | 5.414 | 5.279 | 1.00× |

### SQLite on a temporary file

| Operation | Rows | Prepared loop | Bulk once | Bulk reuse | Loop / reuse |
|---|---:|---:|---:|---:|---:|
| Update | 100 | 4.898 | 4.999 | 5.209 | 0.94× |
| Update | 1,000 | 6.538 | 6.353 | 6.092 | 1.07× |
| Update | 10,000 | 16.485 | 16.225 | 16.648 | 0.99× |
| Erase | 100 | 5.623 | 4.883 | 5.169 | 1.09× |
| Erase | 1,000 | 5.679 | 5.842 | 5.440 | 1.04× |
| Erase | 10,000 | 11.787 | 11.201 | 12.323 | 0.96× |

For this fixture, 10,000 PostgreSQL inputs take 20 grouped executions.
SQLite rebinds a single prepared statement per key. Both paths include
duplicate validation in the bulk calls. The prepared loop assumes valid
input. Small differences between SQLite timings vary across runs.

PostgreSQL erase reuse at 10,000 rows had a 53% coefficient of variation
in the focused run. Its median of 10.0 ms was close to the 10.2 ms median
in the independent three-repetition suite. Treat speedups as estimates.
These comparisons use successful transactions without triggers. Grouping
can affect observable behavior on failure or with statement triggers.

## B7 — PostgreSQL binary COPY

The [import fixture](../benchmarks/postgres/copy.hpp) compares
`without_keys | batch_size{}` with `without_keys | postgres::binary_copy{}`.
Both return the actual affected count. Generated binds one string.
Supplied also binds an integer key. Large uses a 4 KiB string. Wide binds
a string and 31 integers. Each COPY timing includes the table lock,
live type check, encoding, transmission and final command result.
[Preparing COPY](BINARY_COPY.md) retains the client-side plan and repeats
the server checks for every execution.

| Workload | Rows | Grouped once | COPY once | Grouped reuse | COPY reuse | Speedup once | Speedup reuse |
|---|---:|---:|---:|---:|---:|---:|---:|
| Generated | 100 | 1.781 | 1.847 | 1.753 | 1.821 | 0.96× | 0.96× |
| Generated | 1,000 | 3.868 | 3.811 | 3.096 | 4.005 | 1.01× | 0.77× |
| Generated | 10,000 | 19.616 | 14.550 | 21.269 | 14.569 | 1.35× | 1.46× |
| Supplied | 10,000 | 22.872 | 16.067 | 22.112 | 16.431 | 1.42× | 1.35× |
| Large | 1,000 | 36.533 | 28.424 | 35.842 | 28.841 | 1.29× | 1.24× |
| Wide | 4,096 | 35.179 | 12.924 | 36.170 | 12.420 | 2.72× | 2.91× |

At 10,000 rows the one-shot COPY median was 26% lower for generated keys
and 30% lower for supplied keys. At 4,096 wide rows, it was 63% lower.
For 1,000 narrow rows the one-shot medians were close, and reusable
grouped inserts were faster. Prefer grouped inserts for small batches or
when COPY restrictions conflict with the application.

## Measurement and reproduction

GCC 16.2.0 Release, SQLite 3.46.1 and PostgreSQL 17.12 with libpq 17.12
on Docker loopback. The measured interval includes transaction start,
binding, execution, count checks and commit. Data generation, table
setup, readback and cleanup are outside timing. The fixture checks the
stored rows after each batch. Different storage, payloads and network
latency can change the results.

Run `./dev sqlite benchmark` and `./dev postgres benchmark` for the standard
three-repetition suites. The full [SQLite](benchmarks/sqlite-b6-b7.md)
and [PostgreSQL](benchmarks/postgres-b6-b7.md) reports include all
290 cases per SQLite storage mode and 321 PostgreSQL cases with variation
and client memory measurements. The focused run below covers all 78
new cases across the three storage modes. Run from each backend's
benchmark build directory in the tools container with a disposable
PostgreSQL server configured through `REFQL_BENCH_POSTGRES`.

```sh
for mode in memory file; do
    benchmarks/bench_sqlite "$mode" --benchmark_filter='^changes/' \
        --benchmark_enable_random_interleaving=true --benchmark_repetitions=9 \
        --benchmark_report_aggregates_only=true
done
benchmarks/bench_postgres server --benchmark_filter='^(changes|copy)/' \
    --benchmark_enable_random_interleaving=true --benchmark_repetitions=9 \
    --benchmark_report_aggregates_only=true
```
