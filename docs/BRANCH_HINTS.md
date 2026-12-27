# C12 — Branch hints in record decoding and parameter binding

SQLite's eight-integer scan took 3.4% less time with C12a. Its integer
and text scan took 2.3% longer. On PostgreSQL the two hints together
reduced repeated decoding of one buffered row by 8.1%. Full PostgreSQL
scans changed by at most 1.3% with both enabled.

The [shared decoder](../include/refql/detail/mapping.hpp) marks failed
member reads and propagation of a previous error as unlikely (C12a).
The [PostgreSQL codec](../include/refql/postgres/codec.hpp) marks failures
of required and nullable binary reads as unlikely (C12b). A successfully
read NULL remains unhinted. The [macros](../include/refql/refql.hpp) use
standard attributes when available. The [probe](../tests/cpp/branch_hints.cpp)
checked both statement positions with GCC 16.2 and Clang 14, including
empty expansion in C++17 mode. Only GCC built the reflection workloads.

## Elapsed time

The baseline column gives the median time per call. Other columns show
the median paired percentage change from baseline. **Negative means faster.**
The control ran an identical baseline binary in a separate process to
show run-to-run variation.

### SQLite

C12b applies only to PostgreSQL, so C12a is also the combined SQLite build.

| Record or workload | Baseline | C12a | Control |
|---|---:|---:|---:|
| Two integers | 1.869 ms | -1.8% | +0.6% |
| Eight integers | 5.402 ms | -3.4% | 0.0% |
| Integer and text | 2.720 ms | +2.3% | +0.1% |
| Two integers and text | 3.455 ms | -1.2% | +1.3% |
| Integer and two optional fields | 3.159 ms | +1.3% | -0.6% |
| 20-row page | 4.619 µs | -2.9% | -0.7% |
| Repeated single-row decode | 117.230 ns | -0.7% | -1.0% |

### PostgreSQL

| Record or workload | Baseline | C12a | C12b | Both | Control |
|---|---:|---:|---:|---:|---:|
| Two integers | 3.481 ms | -0.1% | -0.2% | 0.0% | +0.5% |
| Eight integers | 10.342 ms | +1.5% | -0.1% | +0.3% | -0.6% |
| Integer and text | 5.115 ms | +2.0% | -0.8% | -1.3% | +0.1% |
| Two integers and text | 5.664 ms | -1.3% | +0.1% | 0.0% | -0.9% |
| Integer and two optional fields | 5.281 ms | +0.3% | -1.6% | +0.6% | -0.8% |
| 20-row page | 55.050 µs | +2.6% | -2.5% | +5.3% | +2.1% |
| Repeated single-row decode | 41.119 ns | -5.2% | -5.6% | -8.1% | -0.9% |

Page timings varied across process restarts. The combined PostgreSQL
build took longer in 26 of 45 page comparisons. The isolated decoder
was faster in 39 of 45 comparisons.

## Method

A temporary probe used GCC 16.2 Release, SQLite 3.46.1 in memory and
PostgreSQL 17.12 over Docker loopback. The client ran on one logical
CPU of an Intel Core i5-12600K. Each backend had a separate executable.
The baseline used the mapping and codec headers from `bb2fc3a`.
Each variant substituted the corresponding C12 header or both headers.
The two existing SQLite hints stayed enabled throughout.

Each of three process launches ran two warm-up rounds and 15 measured
rounds in randomized order. The first five workloads averaged three
prepared SELECT executions per round over 16,384 rows. Text values
contained 48 bytes. The optional integer was NULL in half the rows
and the optional text in roughly two thirds. The 20-row page used the
two-integer and text shape with a limit, averaging 1,100 SQLite calls
or 90 PostgreSQL calls per round. The isolated probe reused a
`record_decoder` on one live row 160,000 times per round, excluding
query execution. Hardware branch-miss counters were unavailable.

## Parameter binding

[C12c](../src/sqlite/statement.cpp) marks failed SQLite binding checks
and their propagation as unlikely. [C12d](../src/postgres/execution.cpp)
does the same for invalid parameter slots, type identifiers and lengths.
Binding three parameters took 3.4–7.2% less time on SQLite and 3.1–4.0%
less on PostgreSQL. Complete lookups and writes showed no consistent gain.

Both baseline and changed builds included C12a and C12b. Each backend
used the same compiled client linked against the two Release libraries.
The control ran another copy of the baseline. Each of six fresh process
groups ran two warm-ups and 11 measured rounds in randomized order.
The table gives median elapsed time and median paired changes over 66
rounds. Negative means faster.

| Backend | Workload | Baseline | Binding hints | Control |
|---|---|---:|---:|---:|
| SQLite | Three integers | 66.07 ns | -7.2% | -0.1% |
| SQLite | Two integers and text | 74.06 ns | -3.4% | 0.0% |
| SQLite | Point lookup | 0.734 µs | +1.3% | +0.6% |
| SQLite | Count-only insert | 97.62 µs | -0.9% | -0.9% |
| SQLite | Rowid keys | 159.46 µs | +0.2% | 0.0% |
| PostgreSQL | Three integers | 36.57 ns | -3.1% | +0.7% |
| PostgreSQL | Two integers and text | 42.00 ns | -4.0% | -0.7% |
| PostgreSQL | Point lookup | 43.55 µs | +0.3% | +1.3% |
| PostgreSQL | Count-only insert | 1.112 ms | -0.6% | +3.4% |
| PostgreSQL | Pipelined keys | 2.990 ms | +2.3% | +1.5% |
| PostgreSQL | Binary COPY | 3.552 ms | 0.0% | +2.2% |

The isolated probe rebound a prepared SQLite statement or cleared and
refilled a reserved PostgreSQL parameter list. Text was three bytes.
Point lookups used a prepared primary-key query on 8,192 rows.
Prepared writes included transaction start, count or generated-key
checks and rollback. Count-only inserts used four groups of 128 rows.
Key retrieval used 512 rows with a pipeline window of 64 on PostgreSQL.
COPY used 2,048 rows. PostgreSQL vacuuming ran between rounds.

## Window validation

C12e reviewed the M12–M14 additions. Five `REFQL_UNLIKELY` hints cover
invalid window projections, invalid specifications and parameter overflow
in [SELECT validation](../src/sql/select.hpp), plus invalid partition keys
and ordering terms in [window validation](../src/sql/window.hpp). Both
backends use these checks. All five branches already return on failure,
so the success path needs no second hint.

The wider trial included catalog reads, projection decoding, checked
SQLite arithmetic, prepared query shape matching and compound SQL
generation. Gains in isolated projection decoding reversed across builds.
Broad SQL validation hints slowed plain SQLite SELECT generation.
Catalog reads and arithmetic showed no consistent improvement.
Those hints were dropped.

The final comparison used a temporary GCC 16.2 Release probe against
`865fb9d` on SQLite 3.46.1 in memory and PostgreSQL 17.12 over Docker
loopback. Each of three process launches ran two warm-ups and 15 measured
rounds. The client ran on one logical CPU. Each round randomized the
order of the baseline, a second copy of the baseline as a control, and
the annotated build. Percentages are median paired changes in wall time.
Negative means faster.

| SQL generation | SQLite baseline | Hints | Control | PostgreSQL baseline | Hints | Control |
|---|---:|---:|---:|---:|---:|---:|
| Plain three-field projection | 269 ns | −0.8% | −1.0% | 262 ns | +0.2% | +0.8% |
| Two-row rolling sum | 341 ns | −3.7% | +0.6% | 396 ns | −3.2% | +0.4% |
| CTE filtering row numbers | 615 ns | −3.3% | −0.3% | 622 ns | −1.8% | −0.4% |
| UNION ALL | 604 ns | −0.1% | −1.8% | 598 ns | −0.8% | +0.3% |

The probe built the query description and called each backend's SQL
generator 9,000 times per round, or 4,000 times for the ranking CTE.
A rolling sum took about 13 ns less to render on each backend. A prepared
SELECT incurs that cost once, before the first execution.

One-shot rolling sums included SQL generation, preparation, execution
and eager decoding. Each round averaged 120 queries for 20 rows or two
queries for 8,192 rows. The small rendering gain did not produce a
consistent end-to-end speedup.

| Rows | SQLite baseline | Hints | Control | PostgreSQL baseline | Hints | Control |
|---|---:|---:|---:|---:|---:|---:|
| 20 | 23.0 µs | +1.0% | +2.1% | 135.4 µs | +0.6% | +0.3% |
| 8,192 | 6.54 ms | +1.2% | −0.3% | 6.35 ms | −0.1% | −0.3% |
