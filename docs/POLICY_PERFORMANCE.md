# C5 policy regression check

The [PostgreSQL benchmark](../benchmarks/postgres/pipeline.hpp) compares
`refql::postgres::pipelined{}` with
`refql::policy_set{refql::postgres::pipelined{}}`. The two forms select
the same 64-command window. See [policy usage](POLICIES.md) and the
[original B3 workloads](PIPELINE_PERFORMANCE.md#workload-and-results).

## Results

A focused run randomly interleaved all 29 pipeline cases over 11
repetitions on PostgreSQL 17.12 with libpq 17.12 over Docker loopback.
Each cell gives the median milliseconds per batch and the coefficient
of variation. Both forms return generated keys in input order.

| Inputs | Prepared single | Prepared set | One-shot single | One-shot set |
|---:|---:|---:|---:|---:|
| 100 | 2.04 (21.6%) | 2.03 (19.2%) | 2.17 (12.0%) | 2.32 (15.1%) |
| 1,000 | 7.85 (23.9%) | 7.34 (60.3%) | 8.96 (25.9%) | 8.47 (21.4%) |
| 10,000 | 61.88 (17.5%) | 61.24 (8.4%) | 60.33 (8.4%) | 60.44 (8.1%) |

The standard three-repeat [PostgreSQL suite](benchmarks/postgres-c5.md)
measured 55.58 / 61.60 ms prepared and 58.49 / 61.51 ms one-shot at
10,000 inputs. The differences shrank or reversed in the interleaved run.
The two runs show no consistent timing penalty for wrapping the option.
Variation was particularly high for 1,000 inputs.

## What the timer includes

Both forms use the same generated-key fixture, explicit transaction, commit
and read-back checks. The benchmark constructs settings before timing.
One-shot timings include preparation, option extraction, execution and
statement teardown. Prepared timings measure repeated execution after the
adapter has already extracted the window. The actual handle and compiled
execution function are identical. Verification of every label and returned
key happens outside the timer.

The suite covers a singleton set on PostgreSQL. Multi-option composition
is exercised by the [non-SQL backend](../tests/crud/dispatch.cpp).
The [SQLite suite](benchmarks/sqlite-c5.md) checks the existing 201 workloads
in each storage mode. SQLite has no production policy adapter in C5.

## Adapter code generation

A separate GCC 16.2 x86-64 probe compiled two wrappers with
`-std=gnu++23 -O3 -DNDEBUG`. Each took the connection, table metadata,
runtime window and usage mode and called `prepare_ordered_insert` with
either `pipelined{window}` or `policy_set{pipelined{window}}`.
Both generated the same instruction sequence with one call to the
compiled driver. The set wrapper reserved 64 stack bytes versus 48 for
the direct call, with corresponding changes to stack offsets. No extra
branch or heap allocation appeared in the wrapper. This observation
applies to the isolated adapter on the pinned compiler.

## Reproduction

Use the [pinned GCC 16.2 Release environment](BENCHMARKS.md#running-the-suite).
Run the suites sequentially.

```sh
./dev postgres benchmark
python3 benchmarks/report.py build/docker/postgres-gcc-16.2/tools --runtime-only
./dev sqlite benchmark
python3 benchmarks/report.py build/docker/sqlite-gcc-16.2/tools --runtime-only
```

For the focused comparison, run the following from the PostgreSQL
benchmark build directory in the tools container with
`REFQL_BENCH_POSTGRES` set to a disposable database.

```sh
benchmarks/bench_postgres server --benchmark_filter='^pipeline/' \
  --benchmark_enable_random_interleaving=true --benchmark_repetitions=11 \
  --benchmark_report_aggregates_only=true
```
