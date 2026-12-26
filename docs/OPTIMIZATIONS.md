# O1–O7 performance review

The largest measured gains came from reusing a prepared write and
removing repeated work from record reads. Neither change requires
loosening value checks. The cost relative to native code depends on how
much work the application performs around its C calls.

## End-to-end dynamic filters

The [application benchmark](../benchmarks/common/application.hpp) builds
and runs two queries per sample. Both paths construct their filters and
resolve the sort field inside the timer. One query has a key bound and
ascending order. The other adds an owning text operand and sorts in
reverse. The native implementation checks column names, physical types,
NULLs and integer representations. Both return owning records.

Median microseconds per **pair** of SELECTs, with 1,000 records each.

| Environment | Handwritten builder and C API | refql dynamic query | Extra per pair | Relative cost |
|---|---:|---:|---:|---:|
| SQLite memory | 552.6 | 621.4 | 68.8 | +12.5% |
| SQLite file | 593.3 | 674.0 | 80.7 | +13.6% |
| PostgreSQL loopback | 906.3 | 1,042.2 | 135.9 | +15.0% |

That works out to about **34 ns per returned row** for SQLite memory
and **40 ns** for SQLite file, including the fixed cost of both queries.
These averages apply to this result size. At one row per query the SQLite
memory pair took 7.74 µs native and 9.33 µs with refql. At 100,000 rows
per query the pair took 58.13 and 66.58 ms respectively.

The handwritten builder supports only the fixture. The library also
handles arbitrary reflected records, field selection, composable
expressions and structured errors. The simpler `scan/native` benchmark
uses prewritten SQL and positional reads. It answers a different question.
For example, the current 100,000-row SQLite memory scan took 21.45 ms
on that native path and 29.90 ms on the public typed SELECT path.

## Changes since M11

These are medians from separate runs of `scan/api/once/100000` and
`stream/all` in milliseconds. Both use the same 100,000-record fixture.

| Environment | Eager before | Eager after | Elapsed reduction | Stream before | Stream after |
|---|---:|---:|---:|---:|---:|
| SQLite memory | 39.96 | 29.90 | 25.2% | 32.96 | 23.73 |
| SQLite file | 40.72 | 31.90 | 21.7% | 34.92 | 23.29 |
| PostgreSQL loopback | 63.91 | 51.75 | 19.0% | 43.96 | 38.08 |

The corresponding native scan also got faster by 6.5%, 5.1% and 13.5%.
System load and scheduling matter, especially on PostgreSQL. The table
cannot isolate the effect of any single code change. The 1,000-row SQLite
public scan showed about 12% variation in both storage modes. The separate
application samples are more consistent at that size.

## Explicit statement reuse

Median milliseconds per committed batch of 10,000 inserts with supplied
keys. Both columns use public CRUD and check every returned key. The
prepared column excludes preparation and teardown of the reusable handle.

| Environment | One-shot insert | Prepared insert | Elapsed reduction |
|---|---:|---:|---:|
| SQLite memory | 46.26 | 22.48 | 51.4% |
| SQLite file | 50.21 | 26.23 | 47.8% |
| PostgreSQL loopback | 639.42 | 455.09 | 28.8% |

Use [prepared CRUD](CRUD.md#preparing-an-operation-for-reuse) for repeated
work. The transaction is explicit in both cases. The benchmark does not
establish a break-even point for short batches.

## Allocation checks

A separate local GCC 16.2 Release probe counted calls to scalar
`operator new` and summed requested bytes during construction or rendering.
It used the benchmark entry type, a prebuilt input vector and a chain of
`id != i` predicates. The byte counts sum allocation requests throughout each
operation, including storage released before it finishes. These implementation-specific observations are outside
the timed suite.

| Case | Allocations before | After | Bytes before | After |
|---|---:|---:|---:|---:|
| IN with 1,000 disposable long strings | 1,002 | 2 | 90,048 | 40,048 |
| Render 128 predicates | 256 | 10 | 483,692 | 13,778 |
| Render 1,024 predicates | 2,048 | 13 | 32,665,776 | 110,549 |

The last case produced the same 21,414-byte SQL length. The
[renderer test](../tests/query/dynamic.cpp) checks mixed expressions,
placeholder order and a 4,096-term chain without handing that chain to a
database parser.

## Follow-up and remaining options

[B1 and C2](BULK_AND_DECODING.md) add bounded multi-row inserts and
execution-aware column lookup for raw SQL loops.

The [SQLite materialization review](SQLITE_MATERIALIZATION.md) covers
S1–S2, the decision to defer S3 and the S4a–S4b extraction and stepping measurements.

1. **PostgreSQL ordering, checked reads and metadata caching are complete in P1–P3.** The
   [materialization investigation](POSTGRES_MATERIALIZATION.md) traced
   most of the large application gap to an extra database sort. It also
   measures the remaining client cost and evaluates metadata caching
   and row-view reuse.
   A separate candidate for repeated writes is reusing parameter scratch
   space and avoiding the extra terminated SQL copy in one-shot libpq calls.
2. **Dynamic projections.** The [C1 measurements](DYNAMIC_PROJECTION_PERFORMANCE.md#implemented-apis)
   cover checked positions and optional batch storage for eager reads.
   Inline variant storage remains deferred.
3. **Consider batching catalog reads for frequent schema checks.**
   PostgreSQL inspection of four tables took 10.59 ms versus 2.75 ms
   for one. Profile catalog round trips before combining requests.
4. **Defer speculative allocation policies.** SQLite has no free exact
   count when stepping. A preliminary exact-reservation experiment showed
   mixed timing results. Avoid hidden count queries, unconditional LIMIT
   reservations and global statement caches. Revisit aggregate construction
   for expensive custom types with a dedicated fixture.

## Reports and reproduction

The [M11 SQLite](benchmarks/sqlite.md) and [M11 PostgreSQL](benchmarks/postgres.md)
reports retain the original 127 cases. The new [SQLite](benchmarks/sqlite-optimized.md)
and [PostgreSQL](benchmarks/postgres-optimized.md) reports contain 145
runtime workloads per storage mode, variation and client peak memory.
The [methodology](BENCHMARKS.md) covers the pinned images and fixture.
Compilation measurements remain the M11 baseline.

Run the following sequentially on an idle host. Each runtime-only report
is written to `runtime.md` in its tools directory.

```sh
./dev sqlite benchmark
./dev postgres benchmark
python3 benchmarks/report.py build/docker/sqlite-gcc-16.2/tools --runtime-only
python3 benchmarks/report.py build/docker/postgres-gcc-16.2/tools --runtime-only
```
