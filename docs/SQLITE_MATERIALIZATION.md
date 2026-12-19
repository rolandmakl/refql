# SQLite materialization after S1 and S2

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
./dev benchmark
python3 benchmarks/report.py build/docker/gcc-16.2/tools --runtime-only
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
