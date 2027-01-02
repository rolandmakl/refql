# Benchmarks

See the [O1–O7 follow-up](OPTIMIZATIONS.md) for before-and-after results,
prepared CRUD timings and an end-to-end comparison with a handwritten
dynamic query builder. The original measurements below remain the baseline.
The [PostgreSQL follow-up](POSTGRES_MATERIALIZATION.md) separates server
ordering costs from client decoding and includes the
[P1–P2](benchmarks/postgres-p1-p2.md) and [P3](benchmarks/postgres-p3.md)
runtime reports.
The [SQLite follow-up](SQLITE_MATERIALIZATION.md) covers required and
nullable reads, statement stepping and the [S1–S2 runtime report](benchmarks/sqlite-s1-s2.md).
The [C1 follow-up](DYNAMIC_PROJECTION_PERFORMANCE.md#implemented-apis)
compares reusable slots and batch storage in the C1
[SQLite](benchmarks/sqlite-c1.md) and [PostgreSQL](benchmarks/postgres-c1.md)
reports. Each C1 storage mode includes 165 cases.
The [B1 and C2 follow-up](BULK_AND_DECODING.md) adds six bulk insert
and four raw decoder cases per storage mode, for 175 total in each.

The [prepared SELECT comparison](PREPARED_SELECT_PERFORMANCE.md) adds
17 workloads for typed and dynamic pages, runtime batches, streams and
the cost of preparing and closing a statement, for 192 cases per storage
mode. The [B2 comparison](BULK_COUNTS.md) adds nine workloads for bulk
inserts with generated and supplied keys, bringing the total to 201.
The [B3 comparison](PIPELINE_PERFORMANCE.md) adds 23 PostgreSQL cases,
including native controls and a [window-size sweep](PIPELINE_PERFORMANCE.md#window-size)
through the public policy. The [C5 comparison](POLICY_PERFORMANCE.md)
adds six cases for policy sets on prepared and one-shot inserts. The
C5 suite has 230 PostgreSQL cases and 201 per SQLite storage mode.
The [B4 comparison](ROWID_PERFORMANCE.md) adds 22 SQLite workloads,
including plan preparation and rowid verification, for 223 per storage mode.
The [B5 group size sweep](GROUP_PERFORMANCE.md) adds 49 workloads to
each suite, for 272 per SQLite storage mode and 279 on PostgreSQL.
The [B6 and B7 comparison](BULK_WRITE_PERFORMANCE.md) adds 18 update
and erase cases on both backends and 24 PostgreSQL import cases.
That brought the total to 290 per SQLite storage mode and 321 on PostgreSQL.
The [B8 and B9 comparison](LOOKUP_AND_MUTATION_PERFORMANCE.md) adds three
lookup cases, two updates and one erase per suite, for 296 per SQLite
storage mode and 327 on PostgreSQL.

The [C8 comparison](VIEW_PERFORMANCE.md) adds twelve workloads per suite,
for 308 per SQLite storage mode and 339 on PostgreSQL.

The [C6 comparison](KEYSET.md#deep-page-benchmark) adds three workloads
under `pagination/` for 311 cases per SQLite mode and 342 on PostgreSQL.

The [ordered page comparison](ORDERED_PAGES.md) adds five workloads
under `ordered_pages/` covering P5, C11 and C6.1. The
[directional comparison](ORDERED_PAGES.md#directional-keyset-pages)
adds ten `directional_pages/` workloads for C11.1 and C6.2, bringing
the total to 326 cases per SQLite mode and 357 for PostgreSQL.
The [M18 composite lookups](#m18-composite-lookups) add two cases,
bringing those totals to 328 and 359.

Run `./dev postgres benchmark-lookup` for the separate
[B12 comparison](LATERAL_LOOKUPS.md). It varies table size independently
of the standard suite and records generic plans and timings for 240 cases.

Run `./dev postgres benchmark-change` for the [B13 comparison](KEY_PREFILTER.md)
of ordinary updates, prefiltered updates and erases. It records generic
plans and 90 timing cases across five table sizes on a disposable server.

The [C12 branch hint comparison](BRANCH_HINTS.md) measures shared and
PostgreSQL decoding hints independently and together. A separate
[binding comparison](BRANCH_HINTS.md#parameter-binding) covers parameter
binding, point lookups and bulk inserts on both backends.

Run `./dev postgres benchmark-stream` for the separate
[P7 and P7f comparison](CHUNKED_STREAMING.md) of wall time, process CPU time,
first-row delay and peak client memory for owning and borrowed streams.

Run `./dev sqlite benchmark-analytics` and `./dev postgres benchmark-analytics`
for the separate [M14 comparison](ANALYTICS.md#measurements) of simple
and recursive CTEs, rolling sums and per-group rankings.

Run `./dev sqlite benchmark-analytics-compare` and
`./dev postgres benchmark-analytics-compare` to compare CTEs and windows
with conventional SQL and C++ on [100,000 rows](ANALYTICS.md#comparing-algorithms-on-100000-rows).

The M11 baseline measures the cost of each level of refql against native
database calls on the same backend. See the [complete SQLite results](benchmarks/sqlite.md)
and [complete PostgreSQL results](benchmarks/postgres.md) for all 127
workloads per storage mode, variation, memory and compilation results.

## Running the suite

Run the following sequentially on an idle machine. Use the same Docker
resource limits for each run. Each report needs its runtime and compilation
inputs. The tools image builds Google Benchmark 1.9.1 in Release mode from
the source archive supplied by Debian. Ordinary refql builds need none of
these tools.

```sh
./dev sqlite benchmark
./dev postgres benchmark
./dev sqlite benchmark-compile
./dev postgres benchmark-compile
./dev sqlite benchmark-report
./dev postgres benchmark-report
```

The first invocation builds the image if necessary. Use `./dev sqlite tools-image`
or `./dev postgres tools-image` to rebuild explicitly. The SQLite runtime command measures private memory
and a fresh temporary file in the container. PostgreSQL uses a disposable
server with one persistent client connection on isolated loopback. Compilation
and report generation do not start a database.

Find the results under `build/docker/sqlite-gcc-16.2/tools/` or
`build/docker/postgres-gcc-16.2/tools/`.

| File | Contents |
|---|---|
| `benchmark/environment.json` | Compiler, build flags, CPU and operating system |
| `benchmark/{sqlite-memory,sqlite-file,postgres-server}.json` | Google Benchmark samples, aggregates and driver context for the selected backend |
| `benchmark/*-memory.json` accompanying each run | Per-process peak RSS and elapsed time for fixture, eager, streaming and first-row runs |
| `benchmark-oneshot/oneshot.json` | PostgreSQL one-shot writes, prepare and close, and reusable plan control |
| `benchmark-upsert/upsert.json` | Conditional inserts, updates and skipped conflicts with handwritten SQL controls |
| `benchmark-expressions/expressions.json` | Computed projections and totals, handwritten SQL and host aggregation |
| `benchmark-relationships/relationships.json` | Relationship timings and catalog row and text counters |
| `benchmark-compile/compilation.json` | Time, memory and sizes for 19 separate consumer probes |
| `benchmark-compile/environment.json` | Compiler and representative commands for the probes |
| `report.md` | Generated tables for review before publishing a new baseline |

For a native Release build enable `REFQL_BUILD_BENCHMARKS` and provide
Google Benchmark 1.9.1. Build the `bench_sqlite` or `bench_postgres` target.
For example, from a configured build directory run

```sh
benchmarks/bench_sqlite memory --benchmark_filter='^scan/.*1000/' --benchmark_min_time=0.1s
```

Use `file` for file-backed SQLite. A direct `bench_postgres server` invocation
requires `REFQL_BENCH_POSTGRES` pointing to an **empty, disposable** database.
The workload creates, populates, commits and drops public tables named
`refql_bench_*`. Interrupted runs can leave tables behind. Prefer the
Docker helper. The runner and report scripts assume Linux, Ninja, GNU
time and Python 3 as supplied in the tools image.

## C18 allocator-aware results

Run `./dev sqlite benchmark-pmr` or `./dev postgres benchmark-pmr`.
The [100,000-row comparison](PMR.md#measurements) separates existing
eager SELECT costs from in-memory record construction and destruction.
The [end-to-end runs](PMR.md#end-to-end-results) compare ordinary SELECT
with a reserved arena, an arena without a caller hint and a reserved pool.
It records retained buffers, PMR allocation requests, upstream calls
and peak upstream bytes with and without vector reservation.

## P8 PostgreSQL one-shot writes

Run `./dev postgres benchmark-oneshot` for seven randomly interleaved
repetitions on the current checkout. The [fixture](../benchmarks/postgres/oneshot.cpp)
creates a fresh 100,000-row table per case. It times 1,024 requests in
one explicit transaction, including command construction, binding and
result checks. Table setup, stored row verification, checks for leaked
statements and rollback are outside the timer. UPSERT takes the update
branch. Prepare and close uses a one-parameter SELECT without execution.

For this comparison we built the same fixture against `71255d8` and P8
in GCC 16.2 Release. We ran eight pairs on the same PostgreSQL 17.12
server over isolated Docker loopback, alternating which executable ran
first. Each executable ran all nine cases once per pair. Values are
median microseconds per request. Reduction is relative to the old median.

| Operation | Before | P8 | Time reduction |
|---|---:|---:|---:|
| INSERT | 172.50 | 111.47 | 35.4% |
| INSERT RETURNING | 185.87 | 113.38 | 39.0% |
| INSERT SELECT | 210.51 | 134.54 | 36.1% |
| UPSERT | 230.89 | 126.34 | 45.3% |
| UPSERT RETURNING | 200.96 | 136.35 | 32.2% |
| UPDATE RETURNING | 209.62 | 130.69 | 37.7% |
| DELETE RETURNING | 200.33 | 110.67 | 44.8% |
| Prepare and close | 111.47 | 77.54 | 30.4% |
| Reused UPSERT control | 48.83 | 50.79 | -4.0% |

The seven one-shot writes took less time in 55 of 56 paired comparisons.
They retain server-inferred parameter checks and reduce the number of
client waits from four to two. [Preparation](DECISIONS.md#d111--postgresql-one-shot-writes)
also benefits reusable plans during setup. The reused control excludes
setup and still issues a single prepared execution. Its samples ranged
from 42 to 81 µs before and 42 to 97 µs after. The small median difference
is inconclusive. Latency and commit costs will vary by deployment.

## M28 query renderer experiment

The [M28 comparison](benchmarks/m28.md) adds joins, grouping with HAVING,
window functions and a prepared CTE with UNION ALL to the original workloads.
The [C21a–C21c comparison](benchmarks/c21.md) measures projection
storage, scalar allocation and Boolean tree growth. The
[C21d–C21e follow-up](benchmarks/c21de.md) measures direct linking of
dynamic predicates. Both use the same fixtures against `257c801`.
The [M28a baseline](benchmarks/m28a.md) records the SELECT renderer
before the [AST experiment](../ROADMAP.md#m28--ast-based-query-renderers).
Run `./dev sqlite benchmark-renderer` or `./dev postgres benchmark-renderer`
to repeat the measurements, including simulated cache and branch counters.
The [M27 benchmark](#m27-sql-expression-trees) measures schema expressions.
It cannot establish the cost of building and rendering a bound query.

### Baseline and workloads

Capture the current renderer before replacing any descriptions. Keep the
same fixtures runnable against both revisions. Record commits, compiler,
Release flags, CPU, database versions and raw samples. Use the same public
queries, schemas, input values, parameter types and backend policies.
Check generated SQL, ordered bindings, result shapes, returned values
and errors against the baseline. Explain any SQL or query plan differences
before attributing an execution-time change to the renderer.

Run both builders on both backends. Include a single-key lookup and a
simple filter as controls, nested arithmetic and CASE, balanced and deep
Boolean trees, empty and variable-length IN lists, and narrow and wide
projections. Extend coverage as each statement family migrates. Exercise
one repeatedly reused shape and a rotating set of distinct shapes with a
reported working-set size. Keep the input sequence identical across runs.

### Measurements

| Question | Report per workload |
|---|---|
| What does query generation cost? | CPU and elapsed ns per query for construction, validation, rendering into an owned SQL string and the combined path without database I/O. Time independent stages with prebuilt inputs. Include temporary storage and cleanup in the combined path. |
| How much space does it use? | Node size and alignment, shape bytes including links and symbol tables, static bytes shared per shape, per-instance inline bytes, owned heap size and capacity, allocation count, total allocated bytes and peak live bytes. Account separately for operands, scratch space and SQL output. |
| How does it use the cache? | Instructions, cycles, L1 instruction and data misses, last-level cache misses and branch misses where available. Report counts per query and rates with their denominators. Separate hardware counters from simulated cache results and record the simulated cache configuration. Mark unavailable counters explicitly. |
| Does it matter to applications? | One-shot latency, prepare cost and repeated execution with changed values. Separate client CPU from elapsed time for database calls. Count how often rendering actually runs. |
| What moved into compilation? | Clean and incremental compile time, peak compiler memory, object and executable sizes, including code and read-only data for typed shapes. |

Use uninstrumented timing runs, separate allocation and cache runs, fixed
iteration counts for profiling and enough repetitions to report median
and spread. Alternate baseline and candidate runs. Consume the output so
the compiler cannot discard the work. Isolate the measured loop from
fixture setup and database I/O when collecting renderer counters.

M28e and M28j share one [comparison](benchmarks/m28.md) after complex
query coverage. Review per-case changes alongside the removed reconstruction
passes, remaining special cases and duplicated code. A static shape should need
no runtime allocation for its tree. Report regressions in simple queries
and prepared reuse separately, even if larger queries improve.

## M27 SQL expression trees

Run `./dev sqlite benchmark-ast` and `./dev postgres benchmark-ast`.
The [fixture](../benchmarks/ast.cpp) creates one table in a transaction
and checks its generated expression against both hand-written SQL and the
[reflected expression](AST.md) before timing. Each repetition measures one
operation on `qty * price - coalesce(discount, 0)`. Setup, transaction
rollback and correctness checks are outside the timed loops.

Median elapsed microseconds per call across seven randomly interleaved
repetitions, GCC 16.2 Release, Core i5-12600K, Docker on WSL2.

| Operation | SQLite 3.46.1 in memory | PostgreSQL 17.12 local container |
| --- | ---: | ---: |
| Parse and own source | 0.392 | 0.393 |
| Resolve and normalize a parsed tree | 0.486 | 0.381 |
| Compare resolved trees | 0.288 | 0.283 |
| Render resolved SQL | 0.231 | 0.231 |
| Inspect catalog and parse its expression | 10.866 | 432.130 |

Inspection includes the catalog query, result decoding and parsing. The
other four measurements are CPU work with prebuilt inputs and include
destruction of each result. PostgreSQL inspection spent 28.2 µs of CPU
time in the client. The elapsed time also includes waiting for the server.
These figures describe explicit schema inspection. M25 query execution
does not run these operations.

## M26 conditional upserts

Run `./dev sqlite benchmark-upsert` and `./dev postgres benchmark-upsert`.
The [benchmark](../benchmarks/upsert.cpp) compares [M26](RELATIONAL_QUERIES.md#conditional-upserts)
with handwritten parameterized SQL through the same low-level refql driver.
Each request binds a key, quantity and revision. A newer revision adds
the incoming quantity to the stored quantity and replaces the revision.
RETURNING yields one quantity on insert or update and no row on a stale
revision. Each path builds the same owning vector and checks every result.

Each repetition starts a transaction and creates a fresh 100,000-row
table. The timer covers 4,096 single-row requests with distinct keys.
Insert requests use new keys. Update and skip requests use the same
existing keys with newer and older revisions respectively. Setup, final
verification of both stored columns for every key and rollback are outside
timing. The numbers exclude durable commit costs.

Prepared cases build the SQL or mapped commands in advance and reuse one
statement. They include binding, execution, decoding and the mapped plan's
shape checks. One-shot cases prepare, execute and close each statement.
The SQL text is fixed. Refql builds each command inside the timer, including
name resolution for the dynamic builder. Both mapped paths return a typed
quantity.

Times are **median microseconds per request** in a GCC 16.2 Release
build over seven randomly interleaved repetitions. Lower is better.

**SQLite 3.46.1 in memory**

| Execution | Outcome | SQL | Typed | Dynamic | Checked SQL |
|---|---|---:|---:|---:|---:|
| Prepared | Insert | 2.28 | 2.54 | 2.51 | 2.34 |
| Prepared | Update | 2.16 | 2.45 | 2.38 | 2.10 |
| Prepared | Skip | 1.52 | 1.66 | 1.67 | 1.51 |
| One-shot | Insert | 6.54 | 9.35 | 9.31 | 7.23 |
| One-shot | Update | 6.68 | 8.29 | 8.98 | 7.69 |
| One-shot | Skip | 5.86 | 8.04 | 7.84 | 7.83 |

Checked SQL uses the same `refql_i32` checks on the two operands and
the sum as the mapped operation. Plain SQL uses the fixture's safe input
range. Prepared mapped calls took 0.14–0.29 µs more than plain SQL across
the three outcomes. With one-shot execution the difference was 1.61–2.81 µs.

**PostgreSQL 17.12 on isolated loopback**

| Execution | Outcome | SQL | Typed | Dynamic | Direct SQL |
|---|---|---:|---:|---:|---:|
| Prepared | Insert | 61.47 | 60.81 | 58.33 | — |
| Prepared | Update | 52.81 | 54.31 | 56.64 | — |
| Prepared | Skip | 51.07 | 48.82 | 45.85 | — |
| One-shot | Insert | 157.66 | 118.01 | 126.61 | 77.19 |
| One-shot | Update | 149.22 | 147.13 | 132.45 | 81.13 |
| One-shot | Skip | 153.79 | 116.68 | 125.48 | 69.45 |

These PostgreSQL numbers include [P8](#p8-postgresql-one-shot-writes).
Prepared cases all execute one reusable statement. For one-shot calls,
the SQL control uses the public driver with a separate statement close
(three waits). Typed and dynamic commands combine execution and close
(two waits). All three check the server's parameter types. Direct SQL
uses `PQexecParams` with client-specified types in one exchange and can
permit assignment casts. The timings therefore include the cost of
different protocol choices. See the [paired comparison](#p8-postgresql-one-shot-writes)
to isolate the effect of P8 on the same commands.

## M25 composable expressions

Run `./dev sqlite benchmark-expressions` and
`./dev postgres benchmark-expressions`. The [benchmark](../benchmarks/expressions.cpp)
computes `(units + 2) * COALESCE(price, 3)` over 32 or 100,000 sales.
Every seventh price is NULL. One query returns every calculated amount
in ID order. Another returns just the sum. Each case checks all outputs
against independently calculated C++ results before timing.

These are median elapsed times from seven randomly interleaved repetitions
per case, with GCC 16.2 in Release mode, SQLite 3.46.1 in memory and
PostgreSQL 17.12 on isolated loopback. Lower is better.

**100,000 inputs, prepared statements, milliseconds**

| Backend | Output | Handwritten SQL | Typed refql | Dynamic refql | C++ sum |
|---|---|---:|---:|---:|---:|
| SQLite | All amounts | 12.69 | 22.18 | 22.07 | — |
| SQLite | Sum | 8.89 | 17.52 | 18.73 | 16.05 |
| PostgreSQL | All amounts | 21.95 | 21.10 | 22.01 | — |
| PostgreSQL | Sum | 9.26 | 9.33 | 9.75 | 22.65 |

**32 inputs, microseconds**

| Backend | Output | SQL prepared | Typed prepared | Dynamic prepared | Typed one-shot | Dynamic one-shot | C++ sum |
|---|---|---:|---:|---:|---:|---:|---:|
| SQLite | All amounts | 4.59 | 7.86 | 8.37 | 15.48 | 15.26 | — |
| SQLite | Sum | 3.32 | 7.01 | 7.04 | 13.54 | 13.82 | 5.23 |
| PostgreSQL | All amounts | 74.37 | 75.03 | 75.66 | 92.93 | 89.26 | — |
| PostgreSQL | Sum | 70.34 | 72.97 | 75.98 | 96.33 | 85.80 | 77.92 |

All paths include binding, execution, decoding and destruction of owning
results. Query construction and runtime field resolution happen before
timing. One-shot calls also render and submit the query on every iteration.
The handwritten SQL uses the same driver, parameter values and result
codecs. The C++ sum fetches both input columns with a prepared refql
projection, materializes all rows and applies `std::accumulate`.

SQLite evaluates extra checks on intermediate values in the generated
SQL. The handwritten expression and C++ loop use the fixture's known
safe ranges. Their timings do not isolate the cost of the builder.
For SQLite the host sum was slightly quicker than the checked expression
in this run. For PostgreSQL the typed sum took about 59% less elapsed
time than fetching all inputs and summing in C++. Only one result crossed
the connection. Small differences between typed and dynamic queries are
inconclusive given run-to-run variation, particularly on PostgreSQL.

## S6 SQLite checked arithmetic

The [M25 workload](#m25-composable-expressions) ran in four separate
Release builds with GCC 16.2 and in-memory SQLite 3.46.1. Baseline is
`0c7cbbd`. S6a specializes each SQLite check by domain and divisor
policy. S6b removes the redundant check around COALESCE in this query.
Each build ran all 18 cases with seven randomly interleaved repetitions
and a minimum time of 0.1 seconds per repetition. The tables report
median elapsed time. The final column gives the reduction from baseline
with both changes enabled.

**100,000 inputs, prepared statements, milliseconds**

| Output | Builder | Baseline | S6a only | S6b only | Both | Reduction |
|---|---|---:|---:|---:|---:|---:|
| All amounts | Typed | 23.07 | 16.18 | 20.32 | 15.49 | 32.9% |
| All amounts | Dynamic | 21.81 | 16.41 | 21.11 | 15.94 | 26.9% |
| Sum | Typed | 17.26 | 12.25 | 17.04 | 11.81 | 31.6% |
| Sum | Dynamic | 17.22 | 12.13 | 17.36 | 11.95 | 30.6% |

**32 inputs, microseconds**

| Output | Builder | Baseline | S6a only | S6b only | Both | Reduction |
|---|---|---:|---:|---:|---:|---:|
| All amounts | Typed prepared | 7.84 | 6.12 | 7.49 | 5.52 | 29.5% |
| All amounts | Dynamic prepared | 7.86 | 5.91 | 7.24 | 5.78 | 26.4% |
| All amounts | Typed one-shot | 15.24 | 12.00 | 15.75 | 11.28 | 25.9% |
| All amounts | Dynamic one-shot | 15.20 | 12.35 | 14.99 | 11.59 | 23.7% |
| Sum | Typed prepared | 6.54 | 4.64 | 6.74 | 4.33 | 33.8% |
| Sum | Dynamic prepared | 6.64 | 4.85 | 6.30 | 4.45 | 33.0% |
| Sum | Typed one-shot | 13.84 | 10.46 | 13.44 | 9.86 | 28.8% |
| Sum | Dynamic one-shot | 15.86 | 10.59 | 16.69 | 10.05 | 36.6% |

S6a accounts for most of the reduction. S6b alone was noisy across
builds. Even the unchanged handwritten sum over 100,000 inputs ranged
from 8.36 to 9.47 ms. With both changes the checked sum took about
12 ms, below the 15.13 ms C++ materialization and sum in the same run.
The benchmark reuses the connection and excludes function registration.

**S6c reassessment.** A separate probe randomly interleaved prepared SQL
variants on the same connection for 17 repetitions. It used the same
driver, bindings and decoding for each variant and checked the outputs.
S6b removed 100,000 SQLite VM instructions per execution on top of S6a.
The prototype fused signed 32-bit addition and multiplication with their
operand and result checks. These are medians in milliseconds.

| 100,000 inputs | Baseline | S6a only | S6b only | Both | Fusion keeping COALESCE input checks | Fusion checking the selected price in multiplication |
|---|---:|---:|---:|---:|---:|---:|
| All amounts | 22.74 | 17.08 | 20.92 | 16.58 | 15.24 | 14.91 |
| Sum | 18.05 | 12.02 | 15.56 | 11.04 | 10.39 | 9.54 |

Keeping branch checks in place saved another 8% for all amounts and 6%
for the sum. Moving price validation saved 10% and 14% respectively
relative to S6a plus S6b. The probe matched the original checks on 1,331
input combinations for this expression. It leaves wider overflow,
division, rounding and the order of errors in arbitrary trees unresolved.
S6c is deferred until a workload justifies implementing and
testing those semantics for specific operations.

## M24 relationship predicates

Run `./dev sqlite benchmark-relationships` and
`./dev postgres benchmark-relationships`. The [workload](../benchmarks/relationships.cpp)
adds 18 `predicates/` cases per backend to the M23 suite. Each case
prepares its SELECT and checks the full ordered result against expected
values before timing. The timer covers repeated execution, binding and
decoding into owning results. The `output_rows` counter records rows
returned. Tables show median **elapsed milliseconds** over seven
randomly interleaved repetitions with GCC 16.2, in-memory SQLite and
local PostgreSQL 17.12. Lower is better.

### Finding matching parents

All alternatives return the same ordered parent IDs. Each of 1,000
parents has 20 reviews or 100 children. The junction case follows one
link per child through a separate table. Child and junction tables have
indexes on their parent keys. Child IDs increase in blocks by parent,
so the cutoff selects every child of either 10 or 1,000 parents.
The [relationship predicate](RELATIONSHIP_PREDICATES.md) uses
`EXISTS`. The equivalent inner join uses `DISTINCT` on parent IDs.

| Path | Children per parent | Matching parents | SQLite EXISTS | SQLite join | PostgreSQL EXISTS | PostgreSQL join |
|---|---:|---:|---:|---:|---:|---:|
| Direct | 20 | 10 | 1.475 | 1.258 | 0.221 | 0.235 |
| Direct | 20 | 1,000 | 0.488 | 1.729 | 2.902 | 4.047 |
| Direct | 100 | 10 | 5.761 | 5.657 | 0.366 | 0.356 |
| Direct | 100 | 1,000 | 0.567 | 7.486 | 1.127 | 16.708 |
| Junction | 100 | 10 | 19.357 | 20.296 | 5.581 | 5.666 |
| Junction | 100 | 1,000 | 0.830 | 22.922 | 2.062 | 32.918 |

When all parents qualified at 100 children each, direct `EXISTS` took
about 1/13 of the join time on SQLite and 1/15 on PostgreSQL. An
existence check can stop at the first qualifying row. When only ten
parents qualified, the direct join was slightly faster on both engines.
The junction timings also converged. These are measurements on clustered
IDs, so test the distribution and indexes of the actual workload.

### Counting related rows

Each case returns 1,000 ordered pairs of parent ID and count. The
alternatives are a correlated `related_count`, a join grouped by
parent ID, and a join to counts grouped by child foreign key. Ordinary
SQL views express the last query with the same prepared decoder. No
counts are cached. All parents have matches here. For sparse data,
preserve empty parents with an outer join and handle zero explicitly.

| Children per parent | SQLite correlated | SQLite grouped | SQLite pre-aggregated | PostgreSQL correlated | PostgreSQL grouped | PostgreSQL pre-aggregated |
|---|---:|---:|---:|---:|---:|---:|
| 20 | 0.854 | 1.183 | 1.203 | 2.849 | 3.403 | 2.350 |
| 100 | 3.112 | 4.937 | 4.804 | 10.126 | 14.319 | 9.272 |

Correlated counts beat the grouped join in all four cases. Pre-aggregation
was fastest on PostgreSQL for both collection sizes. SQLite favored
correlated counts. A count must consider every match, so use `where_has`
when only existence matters.

## M23 relationship loading

Run `./dev sqlite benchmark-relationships` and
`./dev postgres benchmark-relationships`. The [workload](../benchmarks/relationships.cpp)
uses one explicit transaction, in-memory SQLite and a local PostgreSQL
server. Tables, indexes, ANALYZE and correctness checks are outside the
timed region. Tables below show median elapsed milliseconds across seven
randomly interleaved repetitions with GCC 16.2. Lower is better.

### Multiple collections

Each book has three authors, five categories and twenty reviews. Authors
and categories are shared between books through two indexed junctions.
Every collection is populated and each junction pair is unique, so an
inner join preserves all books and deduplication by target ID is valid.
All cases select the same books by primary key range and build the same
owning result in book ID order. Each case checks every ID, association,
text value and collection size before timing. Child order is unspecified.

* `through` uses two [junction includes](RELATIONSHIP_LOADING.md) and a
  direct `to_many` for reviews. It executes four SELECTs for 50 books and
  25 for 1,000 books with the current 128-parent batch size.
* `join` projects the same data in a single six-table query. The database
  can return rows in any order. C++ groups by book ID, removes duplicates
  within each collection and sorts just the books. The review's book ID
  comes from the projected root key.
* `join_view` uses the same query and grouping algorithm with
  [borrowed rows](BORROWED_VIEWS.md). It copies text only when retaining a
  unique record. Both join cases reserve the known collection sizes.

| Books | Strategy | Result rows | Text bytes | SQLite | PostgreSQL |
|---:|---|---:|---:|---:|---:|
| 50 | Through + direct include | 1,450 | 74,800 | 1.06 | 2.55 |
| 50 | Eager join | 15,000 | 3,240,000 | 10.37 | 18.41 |
| 50 | Borrowed join | 15,000 | 3,240,000 | 8.01 | 12.78 |
| 1,000 | Through + direct include | 29,000 | 1,496,000 | 10.00 | 21.88 |
| 1,000 | Eager join | 300,000 | 64,800,000 | 233.14 | 356.51 |
| 1,000 | Borrowed join | 300,000 | 64,800,000 | 161.18 | 190.15 |

The join produces 3 × 5 × 20 combinations per book. Separate reads
return 1 + 3 + 5 + 20 rows. The benchmark counters `result_rows` and
`text_bytes` describe the logical results per iteration. Text bytes are
calculated from the fixed widths of titles (128), author names (16),
category names (8) and review bodies (64). They exclude numeric fields,
protocol framing and database storage. No network traffic was measured.
Throughput counts completed books so extra result rows do not inflate it.

### Single collection control

The original fixture loads 1,000 parents with 128-byte labels and 100
children each. Every case verifies all 100,000 child identities. Compare
`through` with `through_join` for the same junction access path. Both
read the extra 100,000-row junction. The direct cases use the child's
foreign key. Both flat queries order by parent ID for C++ regrouping.

| Result construction | SQLite | PostgreSQL |
|---|---:|---:|
| Direct flat join and regrouping | 31.16 | 62.92 |
| Prepared child lookup per parent | 16.53 | 68.25 |
| Direct include | 19.90 | 33.93 |
| Prepared direct include | 19.71 | 32.20 |
| Direct include with a fresh monotonic arena | 18.94 | 33.27 |
| Junction join and regrouping | 46.95 | 88.55 |
| Include through a junction | 36.13 | 93.37 |

A direct include used nine SELECT executions for this graph. Repeated
prepared lookups used 1,001. With one collection the join repeats the
parent label but there is no multiplication across siblings. PostgreSQL's
junction join finished slightly ahead of the corresponding include here.

On both backends the instrumented arena received 2,001 result allocation
requests and made 16 upstream allocations with a peak of 1,344,064 bytes.
These counts exclude ordinary scratch buffers, statement storage and
database allocations. Timing runs used no allocation counters.

## M20 asynchronous execution

The single-query cases measure how long one caller waits for an answer.
The batch cases measure throughput with 32 independent requests in flight.
Use the [worker selection guide](ASYNC.md#when-to-use-workers) to relate
these measurements to SQLite and PostgreSQL workloads.

Run `./dev sqlite benchmark-async` or `./dev postgres benchmark-async`.
The [C++20 benchmark](../benchmarks/async.cpp) uses the same native
`SELECT 1` and integer decode as M19. The table shows median wall time
in microseconds over seven randomly interleaved repetitions with a 0.1 s
minimum in GCC 16.2 Release. SQLite used a temporary file and PostgreSQL
17.12 ran on loopback. The harness writes `async.json`,
`async_stream.json` and `environment.json` under
`build/docker/<backend>-gcc-16.2/tools/benchmark-async/`.

| Operation | SQLite (µs) | PostgreSQL (µs) |
|---|---:|---:|
| Direct, persistent connection | 0.803 | 44.80 |
| Submit and wait for future | 36.40 | 78.62 |
| Schedule and wait for operation | 36.61 | 76.23 |
| Schedule, run inline callback and wait for delivery | 35.24 | 79.33 |
| Execute an already prepared statement on its worker | 33.08 | 69.26 |
| Await in a coroutine and wait for task | 38.92 | 77.35 |
| Open one worker, query and join | 152.98 | 1,994.36 |
| Enqueue, cancel and collect a waiting job | 0.346 | 0.358 |
| 32 independent operations, one worker, whole batch | 248.26 | 2,157.90 |
| 32 independent operations, four workers, whole batch | 263.38 | 738.02 |

The cancellation case holds the worker behind a latch so no SQL runs.
The batch cases submit all jobs before collecting results. Four PostgreSQL
sessions delivered 43,359 queries/s versus 14,829 with one. SQLite delivered
121,498 versus 128,896 queries/s. The prepared case includes dispatch and
decoding and excludes initial preparation. Its wall-time coefficients of
variation were 8.7% for SQLite and 14.9% for PostgreSQL. Small differences
in these medians should be interpreted cautiously.
Direct execution had the lowest single-query latency on both drivers.

### Bounded delivery

The [mapped benchmark](../benchmarks/async_stream.cpp) reads 1,024
one-integer records and verifies their sum. Each measurement covers the
whole scan. The direct and worker-local loops sum synchronously. The
remaining cases transfer every owning row to a caller waiting on
`next().get()`. The prepared case reuses a worker-local SELECT.

| Scan | SQLite (µs) | PostgreSQL (µs) |
|---|---:|---:|
| Direct | 82.02 | 261.44 |
| Entire scan in one job | 126.49 | 291.03 |
| One buffered row | 14,945.28 | 15,867.76 |
| 32 buffered rows (default) | 702.19 | 857.51 |
| Prepared, 32 buffered rows | 662.28 | 940.21 |

Compared with one slot, the default buffer reduced median wall time
by 95.3% on SQLite and 94.6% on PostgreSQL. Computing the sum on the
worker and returning one value was faster still. The delivery queue is useful
when another thread needs the rows incrementally. Timing will depend
on the consumer's workload, row size, driver buffering and network.

## M19 synchronous pools

Run `./dev sqlite benchmark-pool` or `./dev postgres benchmark-pool`.
The [C++20 workload](../benchmarks/pool.cpp) measures the same native
`SELECT 1` and integer decode on a persistent connection, a fresh factory
connection or a scoped lease. Only the fresh case includes opening and
closing the database in each iteration. The transaction cases also begin
and commit around the query. The lease-only case acquires and returns an
idle connection without issuing SQL.

Median wall time per operation in microseconds, GCC 16.2 Release, nine
randomly interleaved repetitions with a 0.25 s minimum. SQLite uses
a temporary file. PostgreSQL 17.12 uses a disposable loopback server.
Each single-caller pool starts with one session and has a limit of one.

| Operation | SQLite (µs) | PostgreSQL (µs) |
|---|---:|---:|
| Acquire and return a lease | 0.082 | 0.039 |
| Open, query and close | 16.83 | 1,607.85 |
| Query on a persistent connection | 0.777 | 47.51 |
| Query with `with_connection` | 0.874 | 46.27 |
| Scoped query with validation probe | 4.52 | 95.21 |
| Scoped query with backend reset and probe | 4.69 | 176.67 |
| Transaction on a persistent connection | 1.473 | 123.18 |
| Query with `with_transaction` | 1.570 | 128.79 |

Opening and closing for each query took about 19 times as long on
SQLite and 35 times as long on PostgreSQL as the default scoped query. For an already open SQLite connection, the scoped query added
about 97 ns. PostgreSQL variation exceeded the difference between the
persistent and pooled query medians. Their coefficients of variation
were 16% and 29%, respectively. The run cannot establish a speedup
over a persistent PostgreSQL connection.

The PostgreSQL contention case used four caller threads sharing two
sessions. Google Benchmark reported 155.85 µs per operation for this
case, including waits. The harness writes `pool.json` and `environment.json`
under `build/docker/<backend>-gcc-16.2/tools/benchmark-pool/`. See
[pool policies](CONNECTION_POOLS.md#checkout-policies) for the extra
work performed by the reset and validation cases.

## M18 composite lookups

The [workload](../benchmarks/common/changes.hpp) looks up 256 two-integer
keys in a 100,000-row membership table. It checks every result in input
order, including one repeated key and one miss. Both paths use the
default group size of 128. The one-shot call prepares its statements
on each invocation. The reusable plan is prepared before timing starts.
Both timings include binding, execution and decoding.

The full suites ran with `./dev sqlite benchmark` and
`./dev postgres benchmark`. A focused Release run on GCC 16.2 used
`--benchmark_filter=^composite/find/`, nine randomly interleaved
repetitions and a 100 ms minimum per repetition. The table shows median
elapsed time per 256-key call. Reduction is relative to one-shot time.

| Backend | One-shot | Prepared | Time reduction |
|---|---:|---:|---:|
| SQLite memory | 491.6 µs | 279.9 µs | 43.1% |
| SQLite file | 669.8 µs | 449.3 µs | 32.9% |
| PostgreSQL 17 | 1,576.3 µs | 642.2 µs | 59.3% |

These figures measure statement reuse for the same composite lookup.
PostgreSQL ran on local Docker loopback. Its one-shot samples had a
20% coefficient of variation, so the exact reduction may vary.

## M17 driver comparison

Compared the C++23 drivers at `a3a01f7` with the C++20 port using
`./dev sqlite benchmark` and `./dev postgres benchmark`. Both versions
used the same portable result type, GCC 16.2 Release builds, C++26
reflected workloads, SQLite 3.46.1 and PostgreSQL 17.12 over loopback.
Each case ran three times. For each matching case, divide the new median
wall time by the old one and subtract one. The table shows the median
percentage change in each set. Negative values mean less elapsed time.

| Storage | Cases | All cases | Driver calls | Direct C controls |
|---|---:|---:|---:|---:|
| SQLite memory | 326 | -2.6% | -2.8% | +1.5% |
| SQLite file | 326 | +1.5% | -2.3% | +2.8% |
| PostgreSQL | 357 | -3.8% | +3.0% | +1.1% |

The last two columns isolate the 32 `/driver/` cases and the matching
`/native/` calls to SQLite or libpq. The full suite includes reflected
workloads and controls. The control timings also moved between runs.
This comparison checks for broad regressions. Small changes in either
direction need repeated measurements before attributing them to the
language mode.

## C14c diagnostic storage

Compared the M17 binaries at `edd0537` with C14c on Linux x86-64.
Both used GCC 16.2 Release, C++20 drivers, C++26 reflected queries,
SQLite 3.46.1 and PostgreSQL 17.12 over loopback. The benchmark process
and server ran on separate fixed logical CPUs.

| Result type | Inline bytes | C14c bytes |
|---|---:|---:|
| `result<int>` | 128 | 16 |
| `result<std::string>` | 128 | 40 |
| `result<std::vector<std::byte>>` | 128 | 32 |
| `result<void>` | 128 | 128 |

These sizes exclude dynamic allocations. The SQLite and PostgreSQL
benchmark executables shrank by 1.6% and 1.1% respectively.

### End-to-end timing

Each standard workload ran three times per binary. For each matching case
compute the percentage change in median wall time from the inline build.
The table reports the median of those changes. Negative means faster.
The full suite includes the direct C controls.

| Storage | Cases | All cases | Driver calls | Direct C controls |
|---|---:|---:|---:|---:|
| SQLite memory | 326 | -4.7% | +1.3% | -2.1% |
| SQLite file | 326 | -0.6% | +2.9% | -1.7% |
| PostgreSQL | 357 | +0.2% | -0.3% | +1.2% |

A separate check alternated execution order for ten pairs per backend.
It covered one-shot scans of 1,000 and 100,000 rows, wide reads, prepared
hits and inserts, and full streaming. Across 13 refql cases the median
of the per-case median paired changes was +3.9% for in-memory SQLite
and −1.6% for PostgreSQL. The three direct C controls moved −2.9% and
+0.1% respectively. The 100,000-row SQLite driver scan varied from
−25% to +84% across pairs. The repeatable benefit is smaller result
objects. The timings do not establish a general speedup.

### Successful and failed reads

A C++20 probe called `read_value<int>` on one already fetched row with
two columns, integer 1 and a typed NULL. The probe checked each outcome,
counted scalar C++ allocations and timed process CPU outside database I/O.
The table gives median nanoseconds per call across 12 alternating pairs.
Success and 0.1% failure runs used one million calls. All-failure runs
used 150,000 calls.

| Backend | Failures | Inline | C14c |
|---|---:|---:|---:|
| SQLite | 0% | 27.32 | 25.44 |
| SQLite | 0.1% | 26.63 | 26.14 |
| SQLite | 100% | 36.36 | 44.88 |
| PostgreSQL | 0% | 10.87 | 12.03 |
| PostgreSQL | 0.1% | 10.27 | 11.68 |
| PostgreSQL | 100% | 33.80 | 43.37 |

Successful integer reads allocated nothing in either build. A rejected
NULL increased from one to two allocations on SQLite and from zero to
two on PostgreSQL. The PostgreSQL codec constructs a second failure from
the extracted diagnostic. Moving a complete failed result instead
transfers its existing owner. See [diagnostic storage](ERRORS.md#diagnostic-storage).

## Baseline observations

Measured on 19 December 2026 with GCC 16.2.0, libstdc++, CMake, Ninja,
Release `-O3 -DNDEBUG`, C++23 drivers and C++26 mapping and query workloads
with `-freflection`. The client ran on a Core i5-12600K under Linux x86-64
in WSL2. SQLite 3.46.1 used synchronous setting 2 and memory or delete
journaling. PostgreSQL and libpq were both 17.12. The two database engines
have different storage and transport costs. Compare implementations within
a row.

### Reading 1,000 records

Median wall time in microseconds, including one-shot execution and
construction of an owning vector of three-field records.

| Environment | Native | Driver | Mapping | Typed SELECT |
|---|---:|---:|---:|---:|
| SQLite memory | 197 | 277 | 372 | 378 |
| SQLite file | 204 | 267 | 399 | 372 |
| PostgreSQL loopback | 507 | 634 | 588 | 673 |

The SQLite memory run shows a measurable cost for checked decoding and
name-based mapping. Preparing the typed SELECT added little in this sample
relative to the full mapped read. The PostgreSQL driver sample had a 16%
coefficient of variation. These runs cannot establish a reliable ordering
between closely spaced values.

### Reusing a statement for 10,000 inserts

Median wall time in milliseconds per committed batch of supplied keys.
Both columns use reflected binding and return one key per row.

| Environment | One-shot mapping | Reused statement |
|---|---:|---:|
| SQLite memory | 48.1 | 23.2 |
| SQLite file | 48.3 | 26.9 |
| PostgreSQL loopback | 733 | 537 |

Statement reuse reduced elapsed time in each of these runs. Applications
with a stable bulk write can already prepare once and use `bind_record`.
The M11 high-level CRUD benchmark used the one-shot strategy. These measurements do not
establish a cache policy or imply a particular gain on other workloads.

### Streaming 100,000 rows

Peak resident memory in MiB for separate client processes. The fixture
column includes setup, which can determine the peak. PostgreSQL server
memory is outside these measurements.

| Environment | Fixture | Eager | Stream all | Read first and close |
|---|---:|---:|---:|---:|
| SQLite memory | 21.0 | 24.3 | 21.1 | 21.1 |
| SQLite file | 8.1 | 18.1 | 8.1 | 8.1 |
| PostgreSQL loopback | 9.0 | 31.6 | 9.2 | 9.2 |

The PostgreSQL stream took 44.0 ms to consume completely and 36.9 ms to
read one row and close. Closing drains unread results. For an application
that only wants the first row, use an explicit limit. The high-water
measurements include allocator behavior and database setup. Subtracting
independent peaks does not give a precise allocation count.

### Compile-time work

Clean consumer build and link time in seconds, measured once per case.
The library was prebuilt. The full tables include rebuild times, peak
memory and binary sizes.

| Query case | SQLite 5 fields | SQLite 100 | PostgreSQL 5 | PostgreSQL 100 |
|---|---:|---:|---:|---:|
| Typed filter | 3.67 | 3.52 | 3.63 | 3.60 |
| Runtime-selected filter | 4.15 | 10.45 | 4.31 | 10.31 |
| Joined and grouped projection | 2.58 | 2.83 | 2.47 | 3.14 |

The wide dynamic case reached about 802 MiB peak compiler RSS on SQLite
and 818 MiB on PostgreSQL. Runtime selection instantiates support for
candidate fields. This is a useful profiling target. The experiment
measures complete programs and does not isolate a single template.

## What the timer includes

- [Fixtures](../benchmarks/common/dataset.hpp) use 100,000 records, ten
  foreign-key parents and a fixed owning string. Connections, initial
  schema creation, fixture loading and initial query construction are
  outside the execution timer. The `construct` cases time query work
  separately without database calls. `move_pair` transfers a dynamic query
  out and back. Other cases include predicate composition, copying,
  resolving a field, selecting columns and owning a variable-length list.
- [Comparisons](../benchmarks/common/comparisons.hpp) use direct
  [SQLite](../benchmarks/sqlite/backend.hpp) or [libpq](../benchmarks/postgres/backend.hpp)
  calls, checked refql driver calls with manual column positions, reflected
  mapping and public CRUD or query operations. Native code knows the
  fixture's physical types. The library checks inputs and conversions.
  The difference includes validation, allocation and result handling.
- SQLite `once` prepares and finalizes each statement. PostgreSQL `once`
  submits parameters with the SQL. `reuse` prepares before the timer and
  executes repeatedly. SQLite resets the statement. PostgreSQL uses a
  named statement and binary parameters and results. The native and driver
  paths use prewritten SQL. The public API also renders its SQL at execution.
  The O7 `api/reuse` cases prepare a typed CRUD handle outside timing.
  In the mapping tier each standalone `read_record` validates column names
  per row. Entity SELECTs use one layout per execution from O1 onward.
  No run attempts to evict the database or OS page cache.
- [Application comparisons](../benchmarks/common/application.hpp) time
  **two** full reads per iteration. Both resolve a sort field, build the
  query, bind the upper key, prepare or submit, decode and destroy the
  owning vector. The first sorts ascending. The second sorts descending
  and adds a bound, owned text filter. The native builder allowlists fields,
  checks column names once, rejects unexpected types and NULLs, and checks
  integer ranges or binary widths. Both paths verify every record before
  timing. The handwritten builder handles this fixture only. Its errors
  throw exceptions and lack the library's structured diagnostics.
- `hit` and `miss` use a fixed primary key. `scan` reads ordered prefixes
  of 100, 1,000 or 100,000 records. `wide` reads 1,000 ten-column records
  using repeated text under distinct aliases. It measures wider decoding
  without changing the table. The suite validates scan contents and lookup
  outcomes before timing.
- Supplied-key `insert` batches contain 1, 100, 1,000 or 10,000 rows.
  Generated-key batches contain 100 rows. Update and erase use one or 100.
  Each batch includes an explicit transaction and commit except
  `autocommit`, which performs 20 independent inserts. Each insert uses
  RETURNING. Fixture reset and verification of stored rows are outside
  the timer. The mapping tier applies where a complete persisted record is
  bound or read. Mutations with partial records use the other three tiers.
- [High-level cases](../benchmarks/common/workloads.hpp) cover typed and
  dynamic filtering, IN lists, scalar, tuple, named and dynamic projections,
  foreign-key joins, grouped HAVING, single and multi-table inspection and
  cursor consumption. They check result counts or reports. Shared integration
  tests exercise detailed semantics. These cases measure the public operation
  directly and have no corresponding native timing in the report.
- Execution uses Google Benchmark real time with three repetitions.
  Adaptive loops request at least 20 ms per repetition. Writes use fixed
  iteration counts of 20 for single-row batches, three for 100 rows and one
  otherwise. Results are medians. CV is sample standard deviation divided
  by the mean. System load, planner state, storage and Docker scheduling
  all contribute to variation. No regression thresholds are applied.
- [Compilation probes](../benchmarks/compile/probe.cpp) build the C++20
  driver case and six C++26 cases with 5, 20 and 100 fields. The metadata
  case requests table creation. Other cases instantiate mapped reads and
  writes, CRUD, typed and dynamic filters or a joined grouped projection.
  Each clean measurement builds two translation units serially and links.
  Rebuilding only the workload translation unit includes relinking.
  Probes never execute SQL. GNU time reports maximum resident memory.
  Object sizes cover the workload translation unit. Executable sizes
  include linked code and use unstripped Release artifacts.

## M29 defaults and generated columns

Run `./dev sqlite benchmark-defaults` or `./dev postgres benchmark-defaults`.
The [workload and results](benchmarks/m29.md) compare one-shot and
prepared partial inserts against hand-written parameterized SQL using
the same driver, codecs and computed RETURNING result. Timing and C++
allocation counts use separate executables.

## M30 CHECK and expression indexes

Run `./dev sqlite benchmark-constraints` or `./dev postgres benchmark-constraints`.
The [100,000-row comparison](benchmarks/m30.md) measures prepared SQL,
typed and dynamic lookups with full, partial and absent expression indexes.
It also records the four query plans, index sizes and native write costs
with and without a CHECK.

## M31 Dates, times and durations

Run `./dev sqlite benchmark-temporal` or `./dev postgres benchmark-temporal`.
The [100,000-event comparison](benchmarks/m31.md) reports prepared
projection and monthly grouping costs for native SQL, SQL with input
checks, typed queries and runtime-resolved queries.

## M32 Exact decimals and monetary values

Run `./dev sqlite benchmark-decimal` or `./dev postgres benchmark-decimal`.
The [100,000-invoice comparison](benchmarks/m32.md) measures reads, an
indexed range, tax calculation, exact sums and means, running balances
and UPDATE with RETURNING. It also compares summing PostgreSQL BIGINT
coefficients and native NUMERIC amounts.

## M33 JSON and JSONB

Run `./dev sqlite benchmark-json` or `./dev postgres benchmark-json`.
The [100,000-document comparison](benchmarks/m33.md) measures whole
documents, extraction, sums, selective scans, fixed-path indexed filters
and updates with RETURNING. Checked SQL controls separate type validation
from the cost of the query interface. The [S7 and P10 results](benchmarks/m33.md#s7-and-p10)
include separate integer, boolean and string projections for both formats.
