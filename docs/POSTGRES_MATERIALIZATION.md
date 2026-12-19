# PostgreSQL materialization investigation

The [O7 application benchmark](OPTIMIZATIONS.md) measured a 25.44 ms
gap for two queries returning 100,000 rows each. That number includes
database execution and transport. The biggest opportunity in this fixture
was the ordering clause. The second was the required-field reader.
P1, P2 and P3 are implemented. The [O7](benchmarks/postgres-optimized.md),
[P1–P2](benchmarks/postgres-p1-p2.md) and [P3](benchmarks/postgres-p3.md)
reports cover the same 145 cases. See the [P3 results](#p3-results) for
the current measurements and the reassessment of P4.

## Initial end-to-end experiment

The [application workload](../benchmarks/common/application.hpp) runs an
ascending primary-key scan and a descending scan with a text filter.
Both builders return the same owning records. Each variant used the same
connection and fixture with fresh planner statistics. Rows, values and
ordering were checked during warm-up.

| Variant | Median ms per pair at 100,000 rows each | Middle 50% | Median ms at 1,000 rows each |
|---|---:|---:|---:|
| Checked native builder | 83.88 | 82.20–85.57 | 1.050 |
| refql after O7 | 115.74 | 114.34–122.72 | 1.182 |
| Change primary-key ordering only | 93.42 | 91.51–96.40 | 1.141 |
| Change required-field reads only | 110.74 | 110.07–112.71 | 1.154 |
| Both changes | 87.17 | 86.25–88.59 | 1.089 |

GCC 16.2, C++26 reflection, `-O3 -DNDEBUG`, PostgreSQL and libpq 17.12
on isolated Docker loopback. Three warm-up rounds preceded 31 measured
rounds in shuffled order. Timing includes building, binding, executing,
materializing and destroying each result. The combined prototype reduced
the large pair's median by 24.7%. Its median was 3.9% above the native
builder. The smaller workload had overlapping timing ranges. Treat these
as workload-specific observations. The O7 baseline used a separate run
and did not explicitly analyze the freshly loaded fixture.

The combined prototype passed 17 checks in a separate PostgreSQL-only
Debug build. These included four toolchain probes, twelve existing
PostgreSQL tests and a temporary regression test covering both directions
of ordering on a left-joined key, invalid indexes, wrong OIDs and NULLs.

## Why ordering mattered

Before P1 the [renderer](../src/postgres/query.cpp) requested `ASC NULLS FIRST`
and `DESC NULLS LAST` for every field. This implements the [portable ordering
contract](POSTGRES.md#queries-and-streams). The native benchmark uses
`ASC` and `DESC`. The table's primary key cannot contain NULL, so these
queries return identical rows. PostgreSQL still chose different plans.

With the [fixture](../benchmarks/common/workloads.hpp) loaded in a
disposable benchmark database, compare the following plans before cleanup.

```sql
ANALYZE public.refql_bench_entry;
EXPLAIN (ANALYZE, BUFFERS, TIMING OFF)
SELECT id, team, label FROM public.refql_bench_entry
WHERE id <= 100000 ORDER BY id ASC NULLS FIRST;
EXPLAIN (ANALYZE, BUFFERS, TIMING OFF)
SELECT id, team, label FROM public.refql_bench_entry
WHERE id <= 100000 ORDER BY id ASC;
```

In the captured parameterized plans, explicit NULL placement led to
sequential scans and external merge sorts using 6,664 KiB of disk each.
Default ordering used forward and backward primary-key index scans.
Server execution times were 21.25 vs 6.52 ms ascending and 23.27 vs
9.20 ms descending. These plan timings exclude client materialization.
An independent control gave the native builder the same explicit NULL
ordering and raised its pair from 79.30 to 102.91 ms.

**P1** emits only the direction for a primary-key field on the root or
an inner-joined source. Other columns, keys introduced by left joins
and all aggregates keep explicit NULL placement. This relies on the
mapped primary key matching the real schema. Validate pre-existing
tables before relying on that assumption. PostgreSQL still chooses
the plan based on its statistics and costs.

## Isolating client work

One binary `PGresult` held 100,000 records with two integers and a
49-byte string. Every pass reserved the exact vector size and produced
owning records. The timer excluded SQL, transport, validation of the
finished vector and its destruction. The following medians cover 25
shuffled rounds after three warm-ups.

| Read path | ns per row |
|---|---:|
| Native positional | 35.3 |
| Native with type, format, length and NULL checks | 49.7 |
| refql row view with manual conversion | 73.7 |
| refql positional codecs | 76.6 |
| Reflected decoder with one layout per execution | 80.1 |
| Reflected decoder through the buffered callback | 83.3 |
| Standalone name resolution on every row | 109.5 |

The largest client-side increase was at the row-view boundary. The
checked native to buffered callback gap of 33.6 ns per row amounts to
about 6.7 ms for 200,000 rows. This estimate excludes database activity.
Destruction cost roughly 15 ns per row across paths.

The original [required-value accessor](../src/postgres/driver.cpp) called
`nullable_value` and then unwrapped an optional. A separate 41-round test
on one buffer compared the O7 callback at 90.0 ns per row with
69.8 ns for a direct checked read. Reusing the view alone gave 85.4 ns.
The direct prototype combined the checks and extraction in one function,
so these measurements cannot isolate the cost of the optional itself.

**P2** specializes `read_binary<Value>` for `std::string_view` and
`std::optional<std::string_view>`. The compiler selects the NULL handling
with `if constexpr`. At runtime both paths check expiration and bounds
directly, then check OID and binary format even for NULL. The required
path returns bytes or an error directly. The nullable path can also return
an empty optional. Codecs retain length and range checks, and name
resolution still runs once per execution.

## Follow-up measurements

The [standard suite](benchmarks/postgres-p1-p2.md) ran all 145 cases
three times. The numbers below are median milliseconds. The first
two rows include a dynamic builder and checked decoding on both paths.

| Workload | O7 | P1–P2 |
|---|---:|---:|
| Application pair, 100,000 rows each, checked native | 76.49 | 83.14 |
| Application pair, 100,000 rows each, refql | 101.93 | 88.25 |
| Ordered scan, 100,000 rows, refql | 51.75 | 43.67 |
| Stream all 100,000 rows, refql | 38.08 | 25.23 |

The large pair's gap shrank from 25.44 to 5.10 ms. Native timings
also changed between runs. To check the result, a separate harness
linked the same application workload against the saved O7 library,
then the updated library on the same disposable PostgreSQL 17.12
server. Each run reloaded the fixture, ran `ANALYZE`, checked all
returned records in three warm-ups and shuffled native and refql
execution order over 31 measured rounds. Times are milliseconds
per pair, with the middle 50% in parentheses.

| Rows per query | Build | Checked native | refql | Overhead vs native |
|---:|---|---:|---:|---:|
| 100,000 | O7 | 85.07 (83.95–91.61) | 117.38 (114.82–123.89) | 38.0% |
| 100,000 | P1–P2 | 86.46 (84.85–87.82) | 89.48 (87.95–91.56) | 3.5% |
| 1,000 | O7 | 0.958 (0.918–1.042) | 1.138 (1.080–1.211) | 18.8% |
| 1,000 | P1–P2 | 0.950 (0.926–0.988) | 1.021 (0.989–1.045) | 7.5% |

The updated large pair took 23.8% less time. The remaining gap was
3.02 ms in this run and 5.10 ms in the standard suite. Both include
server and transport time. These figures apply to the fixture and
local loopback connection. Reproduce the standard suite with
`./dev postgres benchmark` followed by
`python3 benchmarks/report.py build/docker/postgres-gcc-16.2/tools --runtime-only`.
The 31-round comparison and the following probes used temporary harnesses.

### Buffered results after P2

Each build decoded a preloaded binary result repeatedly using the
reflected record decoder and the buffered callback. Each pass included
reservation, name resolution and constructing owning rows. Timing
excluded SQL, transport, checking the finished vector and destroying it.
P1 has no effect in this test. Medians are nanoseconds per row over
41 rounds after three warm-ups.

| Shape | Rows | O7 | P2 |
|---|---:|---:|---:|
| Two integers and a 49-byte string | 1 | 118.9 | 103.9 |
| Same | 1,000 | 67.4 | 54.9 |
| Same | 100,000 | 89.6 | 79.8 |
| Two integers and eight owning strings | 10,000 | 303.7 | 318.4 |
| Three integers, last one optional and half NULL | 100,000 | 56.4 | 40.7 |

The large three-field record saved 9.8 ns per row, about 2 ms over
200,000 rows. The wide string case was inconclusive. The middle half
spanned 293–323 ns before and 271–394 ns after.

### Initial P3 and P4 experiments

P3 copied each column's binary format and type into a compact vector
once per execution, including the allocation in the measurement. Each
read still checked the expected type, lifetime, bounds, NULL and codec
rules. P4 reused one internal view, changing its row index before each
callback. Neither experiment changed the production driver.

For each shape, all variants used the same buffered result. The probe
added a metadata pointer and a branch to the control too. Compare each
variant to its own control within each shuffled round. Positive values
below mean nanoseconds saved per row, reported as the median of 41
paired differences. Each round decoded at least 5,000 rows across
repeated executions for small results.

| Shape | Rows | P3 | P4 | Both |
|---|---:|---:|---:|---:|
| Two integers and a string | 1 | −15.8 | −3.9 | −16.3 |
| Same | 1,000 | 5.3 | 2.5 | 8.2 |
| Same | 100,000 | 7.1 | 5.2 | 12.4 |
| Two integers and eight strings | 10,000 | 10.8 | 6.2 | 9.0 |
| Three integers, last one optional | 100,000 | 2.1 | 3.0 | 5.1 |

A second run added smaller batches and ten integer fields to remove
string allocation from the wide case. P3 cost 14.8 ns for a single
row, saved 1.8 ns per row at eight rows and saved 5.7 ns at 32 rows.
For 10,000 ten-integer records P3 saved 19.7 ns per row (middle half
9.4–28.3), P4 saved 2.9 ns (−4.5–9.9) and both saved 27.9 ns (21.8–36.7).
For the wide string case, the middle half crossed zero for each
variant in both runs.

On the 100,000-row application shape the combined saving was 12.4 ns
per row in the first run and 9.8 ns in the repeat. Extrapolating to
two such results gives about 2.0–2.5 ms of client time. The individual
effects varied more in the repeat and the end-to-end benefit remains
unmeasured.

These results favored P3 for multi-row buffered results, especially
with many numeric fields. The experiment used a temporary vector
and callbacks that never retained a view. The production version
needed storage with the same lifetime as the underlying result.

## P3 results

The [driver](../src/postgres/driver.cpp) now stores one OID per column
for buffered results of at least 16 rows when all columns are binary.
The [result buffer](../include/refql/postgres/connection.hpp) owns the
array. Its address remains stable across moves. Copied views borrow it
under the existing expiration check. Streams skip the cache. See
[D042](DECISIONS.md#d042--result-owned-postgresql-type-metadata) for
the lifetime and rebuild implications.

### Choosing the threshold

A temporary probe forced caching on or off for the same binary result,
timing allocation, format and type lookup, decoding into owning records
and cache destruction on each pass. The third variant added P4 to P3.
Each run shuffled these three variants over 41 measured rounds after
three warm-ups. The probe checked every decoded field during warm-up.
Numbers are median paired savings in ns per row. Positive means faster.
The last two columns measure the additional benefit of P4 over P3.

| Shape | Rows | P3 run 1 | P3 run 2 | P4 run 1 | P4 run 2 |
|---|---:|---:|---:|---:|---:|
| Two integers and a string | 1 | −15.8 | −15.8 | 1.9 | 0.9 |
| Same | 4 | 0.6 | −0.2 | 3.5 | 4.4 |
| Same | 8 | 1.8 | 1.6 | 4.5 | 4.7 |
| Same | 16 | 3.5 | 3.1 | 5.1 | 4.6 |
| Same | 32 | 6.9 | 6.8 | 3.4 | 4.0 |
| Same | 1,000 | 9.7 | 9.7 | 3.6 | 3.6 |
| Same | 100,000 | 11.5 | 7.8 | 2.7 | 4.7 |
| Ten integers | 10,000 | 20.9 | 20.1 | 4.7 | 2.8 |
| Two integers and eight strings | 10,000 | 50.1 | 27.5 | 2.8 | 12.1 |
| Three integers, last one optional | 100,000 | 2.4 | 3.8 | 2.9 | 4.1 |

Four rows were near break-even. Eight rows gave a modest saving.
The 16-row threshold leaves some margin for narrower results and
different allocators. A caller that reads very few fields of a large
buffer still pays for inspecting all columns. The wide string measurements
varied substantially, particularly for P4.

### Application timings

The full suite completed 145 cases with three repetitions each.
The ordered 100,000-row scan fell from 43.67 to 42.41 ms. The large
application pair rose from 88.25 to 94.99 ms for refql and from 83.14
to 87.30 ms for checked native. Coefficients of variation reached
6.0% and 5.1% respectively for that pair.

The separate 31-round comparison used the saved P1–P2 library and
its matching headers, then the P3 build, on the same disposable server.
Each run refreshed planner statistics and shuffled refql and native
calls as in the [earlier comparison](#follow-up-measurements).
Medians are milliseconds per pair with the middle 50% in parentheses.

| Rows per query | Build | Checked native | refql |
|---:|---|---:|---:|
| 100,000 | P1–P2 | 85.86 (84.56–88.27) | 90.37 (87.44–95.54) |
| 100,000 | P3 | 85.51 (84.83–88.16) | 88.54 (86.80–90.74) |
| 1,000 | P1–P2 | 0.960 (0.924–1.065) | 1.037 (0.986–1.103) |
| 1,000 | P3 | 0.992 (0.933–1.065) | 1.068 (1.004–1.104) |

The large pair took 2.0% less time with P3 in this comparison.
Its median was 3.5% above checked native. For the smaller pair,
both native and refql took about 0.03 ms longer. The overlapping
ranges and the full suite's different results make the isolated
decoding measurements more useful for estimating the cache benefit.

### Reassessing P4

A temporary build switched among checked native, uncached refql, P3
and P3 with internal row-view reuse. The three refql paths used the
same P3 class layouts. This isolates the cache and reuse decisions
within one process. Each run used one connection, a freshly analyzed
fixture, three warm-ups and 51 rounds with all four paths shuffled
in each round. Warm-ups checked the order and contents of every row.
Both application queries, result construction and destruction are timed.

The two runs used different shuffle seeds. Times are median milliseconds
per pair. The final columns give median savings measured within each
round, with the middle 50% in parentheses.

| Rows per query | Run | Native | Uncached | P3 | P3 + P4 | P3 savings | Additional P4 savings |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 100,000 | 1 | 84.884 | 88.996 | 88.100 | 86.306 | 0.833 (−1.038 to 2.084) | 1.888 (0.091 to 3.480) |
| 100,000 | 2 | 85.120 | 88.992 | 86.999 | 86.873 | 1.889 (0.888 to 2.991) | 0.036 (−2.366 to 1.358) |
| 1,000 | 1 | 1.018 | 1.055 | 1.043 | 1.035 | 0.018 (−0.045 to 0.075) | 0.003 (−0.057 to 0.064) |
| 1,000 | 2 | 0.990 | 1.031 | 1.026 | 1.031 | 0.037 (−0.016 to 0.078) | −0.018 (−0.108 to 0.035) |

**Keep P3 and defer P4.** P3 consistently reduced decoding time on
large buffers. P4 saved another 2.7–4.7 ns per typical row in isolation,
equivalent to about 0.54–0.94 ms across 200,000 rows. Its end-to-end
gain varied from 1.89 ms to 0.04 ms in the two runs. That evidence
does little to justify a mutable view inside the callback loop.
Revisit if profiling a real workload shows view construction matters.
Any future implementation should ensure that copied views keep their
original row index and expire with the result.
