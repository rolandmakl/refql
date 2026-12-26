# B2 — Count-only bulk insert measurements

Use [`insert_many(db, rows, refql::without_keys)`](CRUD.md#when-only-the-count-matters) when
an affected row count is enough. Omit the policy when you need the
persisted key for each input. Both accept the same records.

These measurements use the original 128-row cap. See [B5](GROUP_PERFORMANCE.md) for sizing and prepared counts.

## What changes

For a generated key, the default `insert_many` executes once per object to
keep the key associated with the right input. The count-only call can
group up to 128 inputs. With the single bound text column in this fixture,
10,000 inputs need 79 executions, including a final group of 16. The
generated key is never bound. The exception is a table with just a
generated key, where both modes still execute once per input.

The supplied integer keys already allow the same grouping in either mode.
The count path saves the work of returning, decoding, storing and matching
the keys. Both backends still check every bound value.

## Standard suite

The [SQLite](benchmarks/sqlite-b2.md) and [PostgreSQL](benchmarks/postgres-b2.md)
reports contain 201 cases per storage mode. Each cell below shows the median
wall time in milliseconds for **returning keys / count only**, followed by
the ratio of the two times. The standard suite uses three repetitions.

| Keys | Rows | SQLite memory | SQLite file | PostgreSQL |
|---|---:|---:|---:|---:|
| Generated | 100 | 0.158 / 0.029 (5.43×) | 4.568 / 4.713 (0.97×) | 7.172 / 1.622 (4.42×) |
| Generated | 1,000 | 1.710 / 0.468 (3.66×) | 6.041 / 4.803 (1.26×) | 57.114 / 6.777 (8.43×) |
| Generated | 10,000 | 15.867 / 1.676 (9.47×) | 21.321 / 7.628 (2.80×) | 487.137 / 22.795 (21.37×) |
| Supplied | 100 | 0.070 / 0.043 (1.60×) | 4.974 / 4.567 (1.09×) | 1.673 / 1.662 (1.01×) |
| Supplied | 1,000 | 0.544 / 0.288 (1.89×) | 6.207 / 5.778 (1.07×) | 7.395 / 4.511 (1.64×) |
| Supplied | 10,000 | 5.557 / 2.918 (1.90×) | 13.687 / 9.780 (1.40×) | 26.816 / 27.167 (0.99×) |

## Interleaved check

A focused run randomly interleaved the same twelve cases over 11
repetitions per storage mode. The table uses the same units and order.

| Keys | Rows | SQLite memory | SQLite file | PostgreSQL |
|---|---:|---:|---:|---:|
| Generated | 100 | 0.173 / 0.033 (5.18×) | 5.217 / 5.034 (1.04×) | 5.931 / 1.661 (3.57×) |
| Generated | 1,000 | 1.680 / 0.201 (8.35×) | 6.319 / 4.824 (1.31×) | 45.459 / 3.825 (11.88×) |
| Generated | 10,000 | 16.952 / 1.655 (10.25×) | 22.959 / 8.149 (2.82×) | 478.305 / 22.996 (20.80×) |
| Supplied | 100 | 0.093 / 0.048 (1.94×) | 4.965 / 5.049 (0.98×) | 1.704 / 1.624 (1.05×) |
| Supplied | 1,000 | 0.627 / 0.341 (1.84×) | 5.867 / 5.377 (1.09×) | 4.808 / 4.301 (1.12×) |
| Supplied | 10,000 | 6.427 / 3.088 (2.08×) | 12.359 / 9.426 (1.31×) | 28.720 / 24.772 (1.16×) |

The 10,000-row generated-key comparison showed a large improvement in both
runs. For this workload, the interleaved medians were 10.25× faster in
memory, 2.82× faster on a SQLite file and 20.80× faster on PostgreSQL.
File-backed SQLite showed little difference at 100 rows, where each
time includes a commit.

For 10,000 supplied keys both runs favored the count path on SQLite.
PostgreSQL showed a small reversal between runs. Its interleaved
coefficients of variation were 35% with keys and 27% for the count,
so the 1.16× ratio is inconclusive. Choose the API by the result you need.

## Method

The [shared benchmark](../benchmarks/common/comparisons.hpp) uses a
49-byte string per row and either an explicit integer key or a generated
64-bit key. It constructs the input outside the timer. Each sample times
a complete batch in one explicit transaction, including statement setup
and teardown, result checks and commit. The benchmark checks the returned
keys or affected count, then reads back all rows and clears the table
outside the timer. The `bulk/reuse` cases in the full reports exclude
initial preparation and final teardown, so the comparisons above use
`bulk/once` and `bulk/generated/once` as their baselines.

The Release builds used GCC 16.2, SQLite 3.46.1 in memory and on a
temporary file, and PostgreSQL 17.12 with libpq 17.12 over Docker loopback.
Follow the [benchmark guide](BENCHMARKS.md#running-the-suite) and run
the following sequentially.

```sh
./dev sqlite benchmark
./dev postgres benchmark
python3 benchmarks/report.py build/docker/sqlite-gcc-16.2/tools --runtime-only
python3 benchmarks/report.py build/docker/postgres-gcc-16.2/tools --runtime-only
```

For the focused repeat, use the same tools environment and pass these
flags to `bench_sqlite memory`, `bench_sqlite file` and `bench_postgres server`.
Provide a disposable PostgreSQL database for the server run.

```sh
--benchmark_filter='^bulk/(generated/)?(once|count)/' \
  --benchmark_enable_random_interleaving=true --benchmark_repetitions=11 \
  --benchmark_report_aggregates_only=true
```
