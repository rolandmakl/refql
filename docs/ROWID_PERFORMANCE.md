# B4 — SQLite generated-key measurements

At 10,000 inputs, [`rowid_keys{}`](ROWID_KEYS.md) reduced the median
one-shot batch time from 16.34 to 2.77 ms in memory and from 22.12 to
9.70 ms on a temporary file. Both paths returned a checked key for
every input. The rowid path includes its schema check on every execution.

## Focused comparison

The tables show **median microseconds per committed batch** across 11
randomly interleaved repetitions of all 22 B4 cases in each storage mode.
Speedup is the corresponding default `RETURNING` time divided by the
rowid time. Values below 1 mean the default was faster.

### In memory

| Inputs | RETURNING once | Rowid once | Speedup | RETURNING reuse | Rowid reuse | Speedup |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | 5.16 | 20.65 | 0.25× | 2.92 | 7.49 | 0.39× |
| 10 | 20.20 | 23.36 | 0.86× | 18.39 | 9.84 | 1.87× |
| 100 | 170.46 | 53.26 | 3.20× | 178.19 | 36.77 | 4.85× |
| 1,000 | 1,686.29 | 324.33 | 5.20× | 1,634.32 | 287.90 | 5.68× |
| 10,000 | 16,342.97 | 2,768.35 | 5.90× | 15,844.82 | 2,793.65 | 5.67× |

The one-shot crossover in this fixture was between 10 and 100 inputs.
With a prepared handle it was between 1 and 10. A separate preparation
and teardown of the two-statement rowid plan took 12.66 µs. Running the
prepared schema check alone took 5.03 µs in an open transaction.

### Temporary file

| Inputs | RETURNING once | Rowid once | Speedup | RETURNING reuse | Rowid reuse | Speedup |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | 5,038.77 | 5,425.09 | 0.93× | 4,941.88 | 4,944.07 | 1.00× |
| 10 | 5,151.18 | 5,130.95 | 1.00× | 4,956.32 | 4,984.73 | 0.99× |
| 100 | 5,286.02 | 5,227.96 | 1.01× | 5,108.93 | 5,122.88 | 1.00× |
| 1,000 | 6,965.05 | 5,801.71 | 1.20× | 6,727.19 | 5,455.69 | 1.23× |
| 10,000 | 22,119.44 | 9,702.47 | 2.28× | 22,107.74 | 9,457.53 | 2.34× |

Preparation and teardown took 12.39 µs and the prepared check alone took
5.26 µs. The roughly 5 ms cost of small committed batches obscures the
per-row saving. Up to 100 inputs there was no reliable advantage. At
1,000 inputs the one-shot comparison favored rowids in this run and
favored the default in the standard suite. At 10,000 inputs both runs
favored rowids. The 11-repeat coefficients of variation at that size
were 10.0% and 16.7% for one-shot RETURNING and rowids, and 48.7% and
8.4% for the respective prepared calls. Treat the ratios as estimates.

## Method and reproduction

The [complete SQLite report](benchmarks/sqlite-b4.md) covers 223 cases
per storage mode with three repetitions each. Its 10,000-input one-shot
medians were 16.43 / 2.82 ms in memory and 24.20 / 9.47 ms on file.
The pinned Release build used GCC 16.2 and SQLite 3.46.1. The file
database used DELETE journaling and synchronous level 2. The
[PostgreSQL regression run](benchmarks/postgres-b4.md) exercised the
same shared verification fixture as part of its 230 workloads. The
rowid cases run only on SQLite.

The [workloads](../benchmarks/sqlite/rowid.hpp) use the
[shared generated-key fixture](../benchmarks/common/generated_inserts.hpp).
Inputs have distinct owning labels and generated 64-bit keys. The timer
includes one explicit deferred transaction, binding, execution, key
collection and commit. One-shot measurements include statement setup
and teardown. Reuse excludes those two costs. After timing, each
iteration reads back the table and checks the row count, every returned
key against its original label and the unchanged input members. The
verification microbenchmark repeats the driver's eligibility query in a
single transaction. It excludes statement preparation, inserts and commit.

Run the [standard suite](BENCHMARKS.md#running-the-suite) with the pinned
toolchain.

```sh
./dev sqlite benchmark
python3 benchmarks/report.py build/docker/sqlite-gcc-16.2/tools --runtime-only
```

For the focused comparison run from the SQLite benchmark build directory
in the tools container.

```sh
for mode in memory file; do
    benchmarks/bench_sqlite "$mode" --benchmark_filter='^rowid/' \
        --benchmark_enable_random_interleaving=true --benchmark_min_time=0.02s \
        --benchmark_repetitions=11 --benchmark_report_aggregates_only=true
done
```
