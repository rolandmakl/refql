# B5 — Bulk insert group sizes

**Keep the 128-row default for SQLite.** Larger groups did not consistently
reduce elapsed time. On PostgreSQL, try [`batch_size{}`](CRUD.md#choosing-a-group-size)
for large batches of narrow records. In a separate 21-repetition run it
cut median elapsed time by 8.6–12.5% at 10,000 rows. The improvement varied
across runs and wider statements sometimes cost more.

## PostgreSQL at 10,000 rows

The default executes 79 statements. Automatic sizing uses 512 rows per
statement for these records and executes 20. Both counts include a tail.
The table reports median milliseconds per committed batch from a dedicated
randomly interleaved comparison on a fresh instance. CV measures variation
across the 21 repetitions of each case.

| Operation | Default | Auto | Time reduction | Default CV | Auto CV |
|---|---:|---:|---:|---:|---:|
| Generated key, count only | 22.851 | 20.004 | 12.5% | 26.7% | 40.9% |
| Supplied key, count only | 24.190 | 21.944 | 9.3% | 29.6% | 35.8% |
| Supplied key, return keys | 26.534 | 24.265 | 8.6% | 28.1% | 27.5% |

The supplied-key cases also favored automatic sizing in the standard suite
and the sweep below. For generated keys the nine-repetition sweep went the
other way, with automatic sizing 3% slower. Treat the size of the gain as
workload-dependent. All generated-key cases here use `without_keys`.
When retrieving generated keys, the library still associates one insert
with each input. See [SQLite rowids](ROWID_PERFORMANCE.md) and
[PostgreSQL pipelines](PIPELINE_PERFORMANCE.md) for those measurements.

## Group size sweep

Each cell gives the **median milliseconds per committed batch** across
nine randomly interleaved repetitions. Numeric headings are requested
maxima in rows. Default omits the sizing policy. Auto uses the backend
preference. Dashes mark cases outside the sweep. Only the Keys case
returns keys, in input order. The other cases report affected counts.

- Generated binds one string. Supplied and Keys bind the string and an integer key.
- Reuse prepares the generated-key count operation before timing and executes
  three batches per repetition. Each other case measures a one-shot call.
- Large uses a 4 KiB string per row. Wide binds a string and 31 integers.
  Both omit the generated key.

### PostgreSQL

| Workload | Rows | 64 | Default | Auto | 256 | 512 | 1,024 |
|---|---:|---:|---:|---:|---:|---:|---:|
| Generated | 513 | 3.273 | 2.552 | 2.632 | 2.827 | 2.552 | — |
| Generated | 1,000 | 4.494 | 3.597 | 4.013 | 5.326 | 3.817 | — |
| Generated | 1,025 | 4.482 | 5.021 | 3.614 | 4.918 | 3.951 | 3.459 |
| Generated | 10,000 | 25.219 | 20.548 | 21.203 | 20.471 | 21.836 | 20.723 |
| Supplied | 10,000 | 32.212 | 27.244 | 22.553 | 25.211 | 24.704 | 22.803 |
| Keys | 10,000 | 32.833 | 35.344 | 24.229 | 24.098 | 25.333 | — |
| Reuse | 1,000 | 3.756 | 3.678 | 3.342 | 3.526 | 3.584 | — |
| Large | 1,000 | 33.085 | 31.275 | 35.628 | 34.813 | 35.633 | — |
| Wide | 4,096 | 40.055 | 37.879 | 36.958 | 39.570 | 43.781 | 55.401 |

### SQLite in memory

| Workload | Rows | 64 | Default | Auto | 256 | 512 | 1,024 |
|---|---:|---:|---:|---:|---:|---:|---:|
| Generated | 513 | 0.097 | 0.108 | 0.121 | 0.129 | 0.151 | — |
| Generated | 1,000 | 0.198 | 0.203 | 0.220 | 0.235 | 0.299 | — |
| Generated | 1,025 | 0.177 | 0.196 | 0.192 | 0.210 | 0.241 | 0.294 |
| Generated | 10,000 | 1.618 | 1.548 | 1.496 | 1.614 | 1.737 | 1.887 |
| Supplied | 10,000 | 3.190 | 2.940 | 3.038 | 2.993 | 3.182 | 3.211 |
| Keys | 10,000 | 5.786 | 5.737 | 5.949 | 6.189 | 6.460 | — |
| Reuse | 1,000 | 0.156 | 0.151 | 0.155 | 0.162 | 0.176 | — |
| Large | 1,000 | 1.270 | 1.345 | 1.185 | 1.384 | 1.643 | — |
| Wide | 4,096 | 5.420 | 5.350 | 5.609 | 5.965 | 6.291 | 7.519 |

### SQLite on a temporary file

| Workload | Rows | 64 | Default | Auto | 256 | 512 | 1,024 |
|---|---:|---:|---:|---:|---:|---:|---:|
| Generated | 513 | 5.138 | 5.437 | 5.226 | 5.145 | 5.300 | — |
| Generated | 1,000 | 5.661 | 4.949 | 5.007 | 5.627 | 7.134 | — |
| Generated | 1,025 | 5.113 | 5.864 | 5.416 | 5.654 | 5.808 | 5.506 |
| Generated | 10,000 | 8.220 | 7.919 | 7.728 | 7.629 | 8.121 | 8.613 |
| Supplied | 10,000 | 9.710 | 9.667 | 9.893 | 10.004 | 9.442 | 10.857 |
| Keys | 10,000 | 12.118 | 13.010 | 12.170 | 12.451 | 13.572 | — |
| Reuse | 1,000 | 5.492 | 5.600 | 5.318 | 5.597 | 5.553 | — |
| Large | 1,000 | 17.545 | 17.825 | 18.111 | 19.132 | 18.216 | — |
| Wide | 4,096 | 12.265 | 11.567 | 13.736 | 12.856 | 13.772 | 13.650 |

## Interpreting the results

SQLite selects 128 for both Default and Auto. The difference between
those columns illustrates run-to-run variation, particularly with file
commits. The 10,000-row in-memory generated count took 1.548 ms at the
default and 1.887 ms at 1,024.

PostgreSQL automatic sizing targets 4,096 bound values, capped at 512 rows.
For Wide it chooses 128. Forcing 1,024 increased the median from 37.879
to 55.401 ms. Large still selects 512 because the policy uses column
count alone. The 4 KiB payload took 35.628 ms with Auto and 31.275 ms
at the default. Consider a smaller explicit maximum for large values.

The 513 and 1,025 cases leave one row after full groups. At width 512
these require two and three executions respectively. The second case
can reuse a prepared full statement. Counts near a boundary, the cost
of preparing a long statement and commit latency can all affect the result.
Changing width also changes [failure boundaries and statement trigger frequency](CRUD.md#choosing-a-group-size).

## Method and reproduction

The [workloads](../benchmarks/common/group_sizes.hpp) use the same
[checked fixture](../benchmarks/common/comparisons.hpp) on both backends.
Timing includes an explicit transaction, binding, execution, result checks
and commit. Readback and cleanup run outside timing. The measurements use
GCC 16.2, SQLite 3.46.1 in memory and on a temporary file, and PostgreSQL
17.12 with libpq 17.12 over container loopback. Remote latency and different
durability settings may change these results.

Run `./dev sqlite benchmark` and `./dev postgres benchmark` for the standard
three-repetition [SQLite](benchmarks/sqlite-b5.md) and
[PostgreSQL](benchmarks/postgres-b5.md) reports. For the focused sweep,
run the corresponding executable from its benchmark build directory in
the tools container. Use a disposable PostgreSQL database through
`REFQL_BENCH_POSTGRES`.

```sh
for mode in memory file; do
    benchmarks/bench_sqlite "$mode" --benchmark_filter='^groups/' \
        --benchmark_enable_random_interleaving=true --benchmark_repetitions=9 \
        --benchmark_report_aggregates_only=true
done
benchmarks/bench_postgres server --benchmark_filter='^groups/' \
    --benchmark_enable_random_interleaving=true --benchmark_repetitions=9 \
    --benchmark_report_aggregates_only=true
benchmarks/bench_postgres server \
    --benchmark_filter='^groups/(generated|supplied|keys)/(default|auto)/10000/' \
    --benchmark_enable_random_interleaving=true --benchmark_repetitions=21 \
    --benchmark_report_aggregates_only=true
```
