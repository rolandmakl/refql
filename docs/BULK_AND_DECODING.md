# B1 and C2 measurements

[Bulk inserts](CRUD.md#bulk-inserts) reduced execution time substantially
for large groups of supplied keys. [Reusing a raw record decoder](MAPPING.md#reusing-a-raw-record-decoder)
also helped SQLite. The PostgreSQL decoding gain varied across runs.

The [SQLite](benchmarks/sqlite-b1-c2.md) and [PostgreSQL](benchmarks/postgres-b1-c2.md)
reports cover 175 cases per storage mode with three repetitions each.
The tables below show median wall time in milliseconds on GCC 16.2,
SQLite 3.46.1 and PostgreSQL 17.12 over Docker loopback. Compare paths
within one environment. The two backends have different durability and
transport costs.

## Inserting 10,000 rows

| Backend | Prepared single inserts | One bulk call | Prepared bulk | Prepared single / prepared bulk |
|---|---:|---:|---:|---:|
| SQLite memory | 21.81 | 5.67 | 5.59 | 3.9× |
| SQLite file | 26.08 | 12.78 | 11.78 | 2.2× |
| PostgreSQL | 475.90 | 27.63 | 30.95 | 15.4× |

The [benchmark](../benchmarks/common/comparisons.hpp) inserts a string
and supplied integer key per row in one explicit transaction, checks all
returned keys and includes commit. It verifies the final records outside
the timed section. The prepared paths exclude initial preparation and
final teardown. One bulk call includes its internal statement setup and
teardown. At this width 10,000 rows require 78 full groups of 128 and
one group of 16. PostgreSQL therefore executes 79 inserts on the server
instead of 10,000. SQLite also amortizes statement execution and
RETURNING processing across multiple rows.

These measurements apply to supplied keys. Generated keys still use one
execution per input to preserve key association. Small batches can spend
most of their time on commit. Even at 10,000 rows the benefit of retaining
a prepared bulk handle across calls was inconsistent. Start with
`insert_many` and measure repeated fixed-size workloads before retaining
handles.

## Decoding 100,000 rows from raw SQL

| Backend | Standalone read_record | record_decoder | Time saved |
|---|---:|---:|---:|
| SQLite memory | 34.48 | 27.66 | 19.8% |
| SQLite file | 38.78 | 28.93 | 25.4% |
| PostgreSQL | 43.55 | 39.96 | 8.2% |

Both paths reuse a prepared query returning two integers and a string
in primary key order. Both bind, execute, extract checked values and
construct and destroy an owning vector. The decoder resolves the layout
once per result while standalone reads check all column names on each
row. Lists and full-record SELECTs already use an execution-local layout,
so these savings apply specifically to handwritten decoding loops.

## Interleaved repeat

A separate run interleaved the same five cases randomly over 11
repetitions per storage mode. Times below are medians in milliseconds.

| Backend | Prepared single | One bulk call | Prepared bulk | Standalone read_record | record_decoder |
|---|---:|---:|---:|---:|---:|
| SQLite memory | 22.84 | 6.11 | 6.09 | 35.88 | 29.27 |
| SQLite file | 24.76 | 11.76 | 11.42 | 36.92 | 29.16 |
| PostgreSQL | 481.58 | 26.28 | 25.62 | 41.50 | 40.78 |

PostgreSQL prepared bulk time had a 22% coefficient of variation and
one-shot bulk time had 34%. Both runs showed a large improvement over
single inserts. The difference between PostgreSQL decoding paths shrank
to 1.7% in the repeat, below the decoder's 8.1% variation. Treat that
gain as inconclusive. The two SQLite repeats saved 18.4% and 21.0%.

## Reproduction

Use the [pinned benchmark environment](BENCHMARKS.md) and run sequentially.

```sh
./dev sqlite benchmark
./dev postgres benchmark
python3 benchmarks/report.py build/docker/sqlite-gcc-16.2/tools --runtime-only
python3 benchmarks/report.py build/docker/postgres-gcc-16.2/tools --runtime-only
```

For the focused repeat, pass the storage mode and the following options
to the corresponding benchmark executable in the tools container.
Use a fresh disposable server for PostgreSQL, as described in the
[benchmark guide](BENCHMARKS.md#running-the-suite).

```sh
--benchmark_filter='^(insert/api/reuse/10000|bulk/(once|reuse)/10000|scan/(mapping|decoder)/reuse/100000)/' \
--benchmark_min_time=0.02s --benchmark_enable_random_interleaving=true \
--benchmark_repetitions=11 --benchmark_report_aggregates_only=true
```
