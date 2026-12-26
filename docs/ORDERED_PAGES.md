# Indexed ordering and composite keyset pages

The largest gains on this 100,000-row fixture came from matching the
order and page boundary to an index. PostgreSQL's indexed first page
improved from 7.77 ms to 105 µs. With the same composite index in both
builds, typed continuation became 168× faster in SQLite memory, 164×
faster in SQLite file mode and 8.25× faster on PostgreSQL.

## Before and after

Each pair is **before → after** in median elapsed microseconds per
50-row page. The baseline is `b30f66b` (C6). The new build includes
P5, C11 and C6.1.

| Workload | SQLite memory | SQLite file | PostgreSQL |
|---|---:|---:|---:|
| Indexed first page by ranking | 26.9 → 23.9 | 24.3 → 24.4 | 7,769.2 → 104.8 |
| Typed continuation without team index | 4,197.8 → 4,671.3 | 5,392.8 → 5,647.4 | 7,014.5 → 6,063.3 |
| Typed continuation with composite index | 4,596.7 → 27.3 | 4,679.1 → 28.5 | 821.8 → 99.7 |
| Dynamic continuation with composite index | 4,794.6 → 30.4 | 4,772.8 → 28.0 | 789.5 → 108.3 |
| Explicit OR predicate with composite index | 4,641.8 → 4,718.0 | 4,783.4 → 4,789.1 | 832.6 → 11,899.5 |

- **P5** lets PostgreSQL use native order for a required field. The first
  page by ranking was 74× faster. SQLite already used native ordering.
- **C11** declares and verifies the index. Within the new build, adding
  the index on `(team, id)` made the typed continuation 171× faster in
  SQLite memory, 198× faster in file mode and 61× faster on PostgreSQL.
  Without it, SQLite's continuation took 5–11% longer than the baseline.
- **C6.1** expresses the boundary as a strict row comparison. Within the
  new build, the indexed comparison was 173×, 168× and 119× faster than
  the explicit OR predicate respectively. These ratios compare different
  controls and cannot be multiplied.

**PostgreSQL regression for explicit OR filters before [P6](#p6--postgresql-index-bounds).** The manually expanded
predicate took 11.90 ms after P5, up from 0.83 ms. Native ordering can
also make a plan that scans and filters many index entries attractive.
This timing run did not capture execution plans. The library preserves
arbitrary user predicates. Use [`keyset().after(last)`](KEYSET.md#composite-keyset-comparisons)
for this page boundary. See [C6.2](#directional-keyset-pages) for mixed
directions and nullable fields.

## Method

The [fixture](../benchmarks/common/ordered_pages.hpp) copies 100,000
records into a fresh table inside an explicit transaction, creates the
indexes, runs `ANALYZE` and verifies the 50 returned records before timing.
The ranking is a required non-key field with a single-column index and
distinct values. Continuations sort ascending by team then ID, starting
after team 10, ID 50,000. Team 10 is the last of ten equally sized groups.
The explicit control uses `team > 10 OR (team = 10 AND id > 50000)`.
The dynamic case resolves the team by name each iteration.

Elapsed time includes building, binding, executing and materializing
each query. Setup, validation, rollback, index construction and finding
the starting record are excluded. The baseline used the same fixture
with equivalent hand-written composite index DDL. Each storage mode ran
the baseline then the new build, with seven randomly interleaved
repetitions per workload and 50 queries per repetition. Some timings
varied considerably, including a 30% coefficient of variation on the
new PostgreSQL composite case. Small differences are inconclusive.

The runs used GCC 16.2 Release, SQLite 3.46.1 in memory and on a temporary
file, and PostgreSQL 17.12 with libpq 17.12 over isolated Docker loopback.
Use the [benchmark builds](BENCHMARKS.md#running-the-suite) with
`--benchmark_filter=^ordered_pages/ --benchmark_repetitions=7 --benchmark_enable_random_interleaving=true`
to repeat the focused comparison.

## P6 — PostgreSQL index bounds

The [PostgreSQL renderer](../src/postgres/query.cpp) now gives PostgreSQL
an index starting point for the explicit OR case above. It preserves the
original expression and reuses the same three parameters.

```sql
WHERE (team > $1 OR (team = $2 AND id > $3))
  AND (team, id) > (LEAST($1, $2), $3)
ORDER BY team, id LIMIT $4
```

Both OR branches imply the added bound, even when `$1` and `$2` differ.
The descending form uses `<` and `GREATEST`. The [regression test](../tests/postgres/ordered_guard.cpp)
checks both directions against an independent in-memory filter, including
unequal inputs and forced generic prepared plans.

A separate `EXPLAIN (ANALYZE, BUFFERS, TIMING OFF)` probe on PostgreSQL
17.12 reproduced the index scan discarding 95,000 rows before returning
50. With the extra bound, the row comparison became the index condition
and shared buffer hits fell from 11,074 to 8. The OR remained a filter.
These plans depend on data, statistics and available indexes.

The following measurements use the same [fixture](../benchmarks/common/ordered_pages.hpp)
as above, with nine randomly interleaved repetitions of 50 queries per
workload. Run 1 measured `a54b86d` then P6. Run 2 reversed the binary
order on a fresh PostgreSQL server. Values are median elapsed microseconds
per page, before → after.

| PostgreSQL query | Run 1 | Run 2 |
|---|---:|---:|
| Explicit OR | 12,466.3 → 131.2 | 11,968.7 → 164.5 |
| Indexed first page | 105.4 → 123.5 | 92.3 → 84.0 |
| Typed composite keyset | 107.5 → 115.1 | 125.5 → 108.8 |
| Dynamic composite keyset | 116.5 → 114.9 | 110.3 → 120.2 |

The explicit OR page improved 95× and 73×. Timing variation was high
on the short queries, including 51% coefficient of variation on the P6
explicit OR in run 2. The other three workloads retained their SQL and
showed no consistent slowdown across runs.

## Directional keyset pages

The [C11.1 and C6.2 workloads](../benchmarks/common/ordered_pages.hpp)
compare explicit predicates with the equivalent keyset continuation on
the **same directional indexes**. Both queries order by a descending
field and ascending ID. Values are median elapsed microseconds per
50-row page, **explicit filter → keyset**.

| Cursor | SQLite memory | SQLite file | PostgreSQL |
|---|---:|---:|---:|
| Mixed, early | 29.0 → 31.3 | 28.8 → 30.6 | 139.3 → 198.8 |
| Mixed, deep | 4,641.6 → 31.1 | 4,599.7 → 31.7 | 10,734.4 → 186.3 |
| Nullable, early | 30.5 → 38.9 | 29.1 → 38.6 | 154.8 → 241.1 |
| Nullable, deep | 4,495.5 → 37.7 | 4,634.9 → 38.9 | 10,306.3 → 217.2 |
| NULL cursor | 24.9 → 25.4 | 25.3 → 25.4 | 112.5 → 98.6 |

The fixture has 100,000 rows, ten equally sized teams and a score equal
to the team except for team 10, whose score is NULL. Early continuations
skip one record. Deep ones skip 95,001 records for team and 85,001 for
score. The last case starts halfway through the NULL run, where both
forms need only an IS NULL check and a strict ID bound.

Each repetition creates and analyzes the table and verifies the returned
rows outside timing. The timed loop builds, prepares and executes the
query and materializes all 50 records. GCC 16.2 Release, SQLite 3.46.1
and PostgreSQL 17.12 over loopback. The benchmark client ran on a single
CPU with seven randomly interleaved repetitions of 50 iterations.
Use the filter `^directional_pages/` on the [benchmark binaries](BENCHMARKS.md).

Separate plan probes on a similar 100,000-row fixture showed SQLite
merging index searches for the tie, strict inequality and NULL ranges.
PostgreSQL used Merge Append over bounded branches on both custom and
generic plans. The planner can pick a different index per branch.
The extra planning and merging cost more near the start, where the
simple filter has almost nothing to skip. The initial page without a
cursor does not use a compound statement.
