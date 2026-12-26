# SQLite materialization

The largest repeatable benefit was on populated optional fields.
The [O7](benchmarks/sqlite-optimized.md) and [S1–S2](benchmarks/sqlite-s1-s2.md)
reports cover the same 145 workloads per storage mode. Their main scan
uses required fields. A separate experiment below measures nullable reads.

## What changed

S1 adds [nullable primitive reads](../include/refql/sqlite/row_view.hpp)
for INTEGER, REAL, TEXT and BLOB. A built-in optional codec previously
asked whether a value was NULL and then read it through a required
accessor. Each call repeated the lifetime, bounds and storage checks.
The new path looks up the storage class once per value and checks for
NULL before calling SQLite's typed accessor. The storage class can
change on the next row.

S2 removes the intermediate `result<sqlite3_stmt*>` values from
[row access](../src/sqlite/row_view.cpp). The driver checks the weak
lifetime token before reading the statement generation, then checks
the column index. Failures still produce the same diagnostics.

`if constexpr` selects the required or nullable path at compile time.
Both use the same [conversion rules](../include/refql/sqlite/codec.hpp)
for a present value. Optional custom types keep the separate NULL test
because the custom reader controls access to the row. Borrowed byte
lifetimes and owning codec results are unchanged. See [D043](DECISIONS.md#d043--checked-sqlite-extraction-for-required-and-optional-values)
and the [regression tests](../tests/sqlite/codec.cpp).

## Standard suite

Run the following sequentially on an idle host.

```sh
./dev sqlite benchmark
python3 benchmarks/report.py build/docker/sqlite-gcc-16.2/tools --runtime-only
```

GCC 16.2, Release, SQLite 3.46.1. Median milliseconds over three
repetitions. Each scan or stream returns 100,000 rows. The
[application pair](../benchmarks/common/application.hpp) runs two
dynamic queries returning 100,000 rows each.

| Workload | Memory O7 | Memory S1–S2 | File O7 | File S1–S2 |
|---|---:|---:|---:|---:|
| Typed scan | 29.90 | 25.84 | 31.90 | 29.89 |
| Stream all | 23.73 | 21.97 | 23.29 | 23.94 |
| Application pair, refql | 66.58 | 63.54 | 77.52 | 70.02 |
| Application pair, checked native | 58.13 | 57.17 | 75.60 | 62.34 |

The in-memory application pair took 11.1% longer than the checked
native builder after S1–S2, down from 14.5% in O7. File timings varied
considerably, including the native control. The file stream's small
increase falls within the observed variation.

## Controlled read comparison

A temporary harness linked the same source against the saved O7 headers
and libraries, then against S1–S2. Each build used the in-memory
[fixture](../benchmarks/common/workloads.hpp) and shuffled the read
paths within each of 31 rounds after three warm-ups. Warm-ups checked
every output record. Timing included preparation, binding, stepping,
owning vector construction, destruction and statement finalization.
Each query selected two integers and a 49-byte string in key order.

Medians in ns per row for 100,000 rows, with the middle 50% in parentheses.

| Path | O7 | S1–S2 |
|---|---:|---:|
| Native stepping and checked extraction | 247.2 (240.8–260.6) | 255.5 (247.0–266.8) |
| refql stepping and checked native extraction | 263.2 (253.8–271.8) | 259.9 (253.0–269.3) |
| Required primitive accessors | 275.7 (270.4–288.8) | 271.8 (265.8–276.4) |
| Required built-in codecs | 287.1 (280.3–291.4) | 275.8 (269.4–288.5) |
| Typed SELECT | 283.1 (273.3–300.6) | 285.7 (274.1–293.7) |
| Three optional codecs, all present | 345.6 (334.4–355.0) | 288.0 (277.6–296.3) |
| Required key and two optional fields, half NULL | 336.4 (329.9–343.6) | 314.6 (308.4–324.1) |

The all-present case unwrapped the optionals into the same owning
record as the required path. It saved 16.7% at 100,000 rows and fell
from 292.4 to 238.3 ns per row at 1,000 rows. In the mixed case,
SQL CASE expressions returned NULL for both non-key fields on even
IDs. The reader checked presence and substituted zero and an empty
string in the output record. This case saved 6.5% at 100,000 rows.
Compare each path with its own baseline because the mixed query does
additional SQL work. Required-only measurements overlap, so the 13.6%
scan improvement in the standard suite is an uncertain estimate for
other workloads.

## S3 reassessment

**Defer caching the column count.** A temporary driver variant captured
the count on the first returned row and cleared it on statement reset.
It kept the weak lifetime and generation checks. The production driver
still calls `sqlite3_column_count` when constructing each row view.

Two runs shuffled native stepping, current stepping and cached stepping
over 41 measured rounds after three warm-ups. Each pass reused a prepared
statement over 100,000 rows. One loop only counted rows. The other
materialized records through required codecs. Both timed reset and
excluded preparation, output verification and vector destruction.

Median paired savings from caching in ns per row, with the middle 50%
in parentheses. Positive values mean faster.

| Workload | Run 1 | Run 2 |
|---|---:|---:|
| Step and count | 0.55 (−2.24 to 4.29) | 1.68 (−3.95 to 9.52) |
| Step and materialize | −1.37 (−7.32 to 5.50) | −0.83 (−6.40 to 6.90) |

The cache produced no consistent materialization gain. Storing a count
would also require tracking its validity across resets and automatic
statement recompilation. Revisit stepping only if profiling identifies
a larger cost in a specific workload.

## S4 checked extraction and eager reads

S4a removes an intermediate `result<primitive>` from the built-in
[codec](../include/refql/sqlite/codec.hpp) path. Required and optional
values share four driver instantiations. Each [primitive read](../src/sqlite/row_view.cpp)
checks the row and its current storage class before writing the output.
Only a successful read supplies a value to the conversion function.
SQL NULL produces an empty optional or the existing storage mismatch
for a required field. The [codec tests](../tests/sqlite/codec.cpp)
compare diagnostics with public accessors, including stale rows.

S4b lets an eager SELECT or list deliver each local row view directly
to its callback. The [shared advance operation](../src/sqlite/statement.cpp)
returns the step code and any local failure message. An earlier version
returned `result<void>` on every step and lost some of S4a's gain in the
first comparison. Manual and lazy callers still receive an optional row.
The [statement tests](../tests/sqlite/statement.cpp) check that copied
views expire and that callback and native failures both permit prepared
statement reuse. See [D056](DECISIONS.md#d056--compact-sqlite-extraction-and-shared-statement-advancement).

### S4 measurements

The [application benchmark](../benchmarks/common/application.hpp) times
two dynamic queries, each returning 100,000 records. Both paths build the
queries, bind parameters, check values and construct owning vectors.
The native builder handles this particular fixture. The scan benchmark
times one ascending query over the same records.

Release builds used GCC 16.2, SQLite 3.46.1 and Google Benchmark 1.9.1
in the tools container. The baseline was `a7471ad`. Each of 25 rounds
shuffled the three binaries on one logical CPU. Each binary ran two
randomly interleaved repetitions with `--benchmark_min_time=1x`.
The table gives median elapsed milliseconds across 50 samples per cell.

| Workload | Baseline | S4a | S4a and S4b |
|---|---:|---:|---:|
| Application, memory | 66.74 | 66.12 | 66.13 |
| Application, file | 68.78 | 67.38 | 68.13 |
| Checked native application, memory | 58.38 | 58.65 | 58.91 |
| Checked native application, file | 61.14 | 61.67 | 61.79 |
| Typed scan, memory | 26.06 | 26.04 | 26.13 |
| Driver scan, reused statement, memory | 25.93 | 26.28 | 25.73 |

Combined application medians fell by about 1%. Comparing the mean of
each round's two repetitions, the combined build was faster than the
baseline in 16 of 25 memory rounds and 14 of 25 file rounds. It beat
S4a alone in 10 of 25 rounds on each storage mode. The measurements
show no consistent additional application speedup from S4b.

A separate check isolated the two traversal paths in the same final
binary. Each pair reused one prepared statement and the same callback,
shuffling the order for 51 rounds after three warm-ups. Timing included
reset and excluded vector destruction and result verification. For
100,000 records, counting rows took 11.44 ms through `step()` and
11.45 ms through direct callbacks. Decoding into a vector took 22.68 ms
and 22.42 ms respectively. The direct path won 31 of 51 decoding rounds.
These differences are small relative to run-to-run variation.
