# C21d–C21e — Dynamic Boolean predicates

The changes removed most of the extra instructions for a dynamic chain
of 16 comparisons. **The remaining difference from `257c801` was +0.3%
on SQLite and +0.5% on PostgreSQL**. A balanced tree used about 8%
fewer instructions than the baseline on both backends. These are
simulated client instruction counts. CPU timings varied across runs.

[SQLite data](c21de-sqlite.csv) · [PostgreSQL data](c21de-postgres.csv) ·
[C21a–C21c measurements](c21.md)

## Where the savings came from

The public operators still own their inputs. C21d passes the owned
right operand to the internal append operation by rvalue reference.
C21e uses the sizes of two complete predicates to [link the roots
directly](../AST.md#building-runtime-projections). Repeated runtime
HAVING clauses use the same path. C21f remains deferred. The shared
validator continues to check every link.

Simulated instructions per dynamic chain. Each stage runs independently.
Combined includes construction, validation, rendering and destruction.

| Stage | SQLite `257c801` | C21a–c | C21a–e | PostgreSQL `257c801` | C21a–c | C21a–e |
|---|---:|---:|---:|---:|---:|---:|
| Build | 20,584 | 23,216 | 21,220 | 20,560 | 23,216 | 21,262 |
| Validate | 2,924 | 3,850 | 3,850 | 2,924 | 3,850 | 3,850 |
| Render | 13,696 | 12,267 | 12,267 | 13,696 | 12,278 | 12,278 |
| Combined | 37,404 | 39,528 | 37,532 | 37,380 | 39,539 | 37,585 |

Relative to C21a–c, the deep build took 8.6% fewer instructions on
SQLite and 8.4% fewer on PostgreSQL. That reduced combined instructions
by 5.0% and 4.9%, respectively. The production version checks the
combined node count before narrowing indexes and supports combining
a tree with itself. Its instruction counts differ slightly from the
earlier experimental implementation.

## Timing against `257c801`

Each percentage is the median of 13 per-shape changes,
`100 × (after / before − 1)`. Negative values mean lower cost.

| Stage | SQLite CPU | Repeat | Instructions | PG CPU | Repeat | Instructions |
|---|---:|---:|---:|---:|---:|---:|
| Typed build | +20.8% | +18.6% | +11.4% | +10.3% | +9.6% | +11.7% |
| Typed combined | -5.9% | -8.6% | -1.9% | -7.2% | -6.2% | -1.5% |
| Dynamic build | +13.8% | +14.0% | +15.0% | +26.1% | +14.3% | +15.4% |
| Dynamic combined | -1.8% | -0.3% | +1.3% | -5.4% | -5.5% | +1.5% |

Selected combined workloads. Both Boolean shapes contain 16 leaves.
Deep adds one leaf at a time. Balanced joins equal-sized subtrees.

| Dynamic shape | SQLite CPU | Repeat | Instructions | PG CPU | Repeat | Instructions |
|---|---:|---:|---:|---:|---:|---:|
| Scalar | -6.6% | -0.3% | -9.1% | -10.6% | -12.6% | -10.1% |
| CASE | -10.7% | +5.4% | -8.2% | -7.0% | -11.8% | -8.9% |
| Balanced | -10.2% | -11.5% | -8.1% | -6.9% | -16.5% | -7.9% |
| Deep | +4.2% | +8.9% | +0.3% | +4.0% | -27.6% | +0.5% |

The first SQLite deep timing had three batches above 7 µs and four
near 2.6 µs. PostgreSQL changed direction on the repeat. These two
passes alone do not establish a reliable deep-query CPU improvement.

Two additional offline pairs used the same executables pinned to
logical CPU 2. SQLite ran before, after, after, before. PostgreSQL
reversed that order. The [seven-batch samples](c21de-pinned.csv)
still show timing variability. Each entry gives the median CPU
nanoseconds for `257c801` → C21a–e.

| Dynamic combined | First pair | Second pair |
|---|---:|---:|
| SQLite deep | 2,843 → 2,648 (−6.9%) | 2,537 → 2,957 (+16.6%) |
| PostgreSQL deep | 2,654 → 2,679 (+0.9%) | 2,554 → 2,643 (+3.5%) |
| SQLite balanced | 3,177 → 3,168 (−0.3%) | 3,113 → 2,844 (−8.6%) |
| PostgreSQL balanced | 3,128 → 2,990 (−4.4%) | 3,197 → 2,863 (−10.4%) |

Balanced queries took less CPU in all four comparisons on both engines.
Deep queries remained timing-sensitive. The smaller instruction gap
does not guarantee an equivalent change in CPU time.

## Allocations and compatibility

All 104 measured allocation records per backend matched C21a–c,
including peak live bytes. The arrows show `257c801` → C21a–c → C21a–e.

| Dynamic shape | SQLite calls | PG calls | SQLite peak B | PG peak B |
|---|---:|---:|---:|---:|
| Scalar | 17 → 5 → 5 | 16 → 4 → 4 | 920 → 751 → 751 | 920 → 448 → 448 |
| CASE | 29 → 13 → 13 | 29 → 13 → 13 | 2,015 → 1,111 → 1,111 | 1,712 → 1,111 → 1,111 |
| Balanced | 80 → 63 → 63 | 80 → 63 → 63 | 8,624 → 4,224 → 4,224 | 8,624 → 4,224 → 4,224 |
| Deep | 44 → 41 → 41 | 44 → 41 → 41 | 3,913 → 3,208 → 3,208 | 3,913 → 3,208 → 3,208 |

The 26 fixed shapes per backend produced identical SQL and ordered
bindings across revisions. The paired layout exports matched the
[SQLite](c21-sqlite.tsv) and [PostgreSQL](c21-postgres.tsv) C21a–c
files byte for byte.

## Method and checks

The [M28 procedure](m28.md#reproduction-and-limits) ran on prebuilt
Release executables with GCC 16.2.0, C++20 drivers, C++26 reflection
and `-O3 -DNDEBUG` on an i5-12600K under WSL2. SQLite 3.46.1 used an
in-memory database. PostgreSQL and libpq 17.12 used isolated loopback.
Each backend ran 110 offline and 24 database workloads per revision.
The baseline library sources matched `257c801`. Both sides used the
same [fixture](../../benchmarks/renderer/main.cpp).

The first pass measured SQLite before and after, then PostgreSQL after
and before. The offline repeat reversed each pair and included the
saved C21a–C21c executable. Each CPU time is the median of seven
calibrated batches. Callgrind 3.24 simulated 1,024 iterations per case.
The CSVs include interquartile ranges, cache counters and wall times
for database execution. Client CPU excludes PostgreSQL server work.

The [C++20 tree tests](../../tests/sql/statement.cpp) check direct
composition against general attachment, self-composition, malformed
links, deep chains and PMR exhaustion. The [query tests](../../tests/query/scalar.cpp)
exercise repeated binding and operand reuse. The [grouping tests](../../tests/query/reductions.cpp)
combine typed and dynamic HAVING clauses. A separate ASan and UBSan
probe compared 2,000 randomized trees with mixed allocation resources
against general attachment. The shared validator rejected all 1,293,414
single-edge corruptions.
