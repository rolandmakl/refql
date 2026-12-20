# B3 — Pipelined PostgreSQL insert measurements

For 10,000 generated-key records, the median time for a prepared
[refql pipeline](PIPELINED_INSERTS.md) was 57.67 ms. The sequential
prepared call took 486.81 ms (8.44× as long). Both returned one verified key per input.
When only a count was needed, [B2](BULK_COUNTS.md) took 21.77 ms.

## Workload and results

The [B3h PostgreSQL report](benchmarks/postgres-b3h.md) includes
224 cases with three repetitions each. A second run randomly interleaved
all 23 pipeline cases over 11 repetitions. The table shows medians from
that second run, in milliseconds per batch. B1 / B3 compares the two
prepared refql operations.

| Inputs | B1 prepared | B3 prepared | B1 / B3 | B3 one-shot | Native sequential | Native pipeline | B2 count |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 100 | 5.77 | 2.10 | 2.75× | 2.29 | 6.11 | 1.79 | 1.68 |
| 1,000 | 44.16 | 7.70 | 5.74× | 7.57 | 45.04 | 7.81 | 3.52 |
| 10,000 | 486.81 | 57.67 | 8.44× | 59.06 | 475.85 | 55.25 | 21.77 |

The [benchmark](../benchmarks/postgres/pipeline.hpp) inserts distinct
text labels with a generated 64-bit key. Each timed iteration includes
one explicit transaction, encoding, execution, key collection when
requested and commit. Both native paths use a prepared libpq command
with binary parameters and results. B1 prepared, B3 prepared and the
native controls exclude statement creation and teardown. B3 one-shot
includes both. B2 groups records without returning keys and includes
statement setup. After timing, the benchmark reads back the table and
checks the count, every label, all returned key associations and the
unchanged input keys before clearing the table.

At 10,000 inputs the interleaved coefficients of variation were 22.2%
for prepared B3, 14.8% for one-shot B3 and 4.2% for native pipelining.
The standard three-repeat suite measured 465.79 ms for B1 and 80.82 ms
for prepared B3. The difference between the two runs illustrates why
small timing differences need caution. These measurements used Docker
loopback. Network latency, storage and server load affect the result.

## Comparison with the original pipeline

The [original B3 suite](benchmarks/postgres-b3.md) used a fixed window
and direct socket polling. B3h uses the public runtime policy and libpq
socket waits. The table compares the separate 11-repeat interleaved runs
for 10,000 inputs, in milliseconds per batch.

| Run | B1 prepared | B3 prepared | B1 / B3 | B3 one-shot | Native pipeline | B2 count |
|---|---:|---:|---:|---:|---:|---:|
| Original B3 | 500.28 | 59.57 | 8.40× | 55.85 | 56.53 | 21.97 |
| B3h | 486.81 | 57.67 | 8.44× | 59.06 | 55.25 | 21.77 |

Both runs show a similar advantage over sequential execution. The
variation is too large to attribute a speed change to B3f–B3h. These
runs do not isolate the cost of the wait function or compare against
a template specialized for each window size.

## Window size

The [benchmark](../benchmarks/postgres/pipeline.hpp) now passes
`refql::postgres::pipelined{width}` to `prepare_insert_many` for 10,000
inputs. The 64-command sweep case and the default policy are independent
samples of the same operation.

| Commands per window | 8 | 16 | 32 | 64 | 128 |
|---|---:|---:|---:|---:|---:|
| B3h median ms | 121.79 | 83.29 | 68.69 | 59.54 | 54.43 |
| Original B3 median ms | 114.64 | 85.24 | 67.80 | 57.59 | 50.66 |

We kept **64 commands** as the default. For 10,000 inputs that means
157 sync points. Going from 32 to 64 reduced the B3h median by 13%.
Going from 64 to 128 reduced it by another 9% while doubling the maximum
number of encoded inputs and outstanding results. Larger windows can
also allow more commands to execute before a local key error is detected.

## Memory

Separate 10,000-input processes peaked at 12,528 KiB for prepared B1,
12,520 KiB for prepared B3 and 12,448 KiB for the native pipeline.
The count-only process peaked at 12,436 KiB. These whole-process figures
include the fixture and post-run verification map. They cannot isolate
driver allocations or predict the cost of large payloads. The driver
buffers one window of encoded values and results. The returned key
vector grows with the total number of inputs.

## Reproduction

The [pinned environment](BENCHMARKS.md#running-the-suite) used GCC 16.2
in Release mode and PostgreSQL 17.12 with libpq 17.12.

```sh
./dev postgres benchmark
python3 benchmarks/report.py build/docker/postgres-gcc-16.2/tools --runtime-only
```

For the focused repeat run the benchmark executable inside the tools
environment with `REFQL_BENCH_POSTGRES` set to a disposable database.

```sh
benchmarks/bench_postgres server --benchmark_filter='^pipeline/' \
  --benchmark_enable_random_interleaving=true --benchmark_repetitions=11 \
  --benchmark_report_aggregates_only=true
```
