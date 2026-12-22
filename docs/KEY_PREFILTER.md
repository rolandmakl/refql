# B13 — PostgreSQL bulk updates and erases

On 100,000 rows, prefiltering a prepared 512-key group cut the median
from 9.146 to 2.793 ms. The ordinary 128-key default took 2.972 ms for
the same inputs. On one million rows the ordinary 512-key group already
used the index and prefiltering increased time from 3.434 to 3.795 ms.

Try [`postgres::key_prefilter{}`](CRUD.md#bulk-updates-and-erases) when
a large update group scans an indexed table. Compare it with smaller
ordinary groups. The extra predicate can add work when the join already
uses an index. Erases already name the target keys directly.

For a record with one non-key column and an integer key, the ordinary
join ends with `WHERE t.id = v.id`. A prefiltered two-row update adds
`AND t.id IN ($2, $4)`. Those slots are the last parameters of the
two typed VALUES rows. The number of bindings and round trips is unchanged.
The planner decides whether to use the index.

## Method

Run `./dev postgres benchmark-change` on an idle host. The
[benchmark](../benchmarks/postgres/changes.cpp) used GCC 16.2 Release,
PostgreSQL and libpq 17.12, Docker loopback and an Intel Core i5-12600K.
The runner writes plans and timings to
`build/docker/postgres-gcc-16.2/tools/benchmark-change/change-<rows>.json`.

The fixture has a text label and an indexed integer primary key. Each call
uses 512 distinct shuffled keys, including 52 misses. Updates replace
short labels with longer strings. Every execution checks for 460 affected
rows and rolls back. Timing covers the refql call, including validation,
binding and server execution. It excludes transaction control, vacuuming
and initial preparation for reusable plans. Each repetition warms up
with six calls, then averages five timed calls. Tables report the median
of seven randomly interleaved repetitions in milliseconds per call.

## Plans

The benchmark captures `EXPLAIN (GENERIC_PLAN, COSTS OFF)` for the
generated SQL before timing. Timed executions use normal PostgreSQL
plan selection, so custom plans can differ. The ordinary update plans
used a hash join for sequential scans and a nested loop for index scans.

| Rows | Update 128 | Update 256 | Update 512 | Prefilter, all widths | Erase, all widths |
|---:|---|---|---|---|---|
| 1,000 | Sequential | Sequential | Sequential | Index | Index |
| 10,000 | Sequential | Sequential | Sequential | Index | Index |
| 50,000 | Index | Sequential | Sequential | Index | Index |
| 100,000 | Index | Index | Sequential | Index | Index |
| 1,000,000 | Index | Index | Index | Index | Index |

## Updates

Each cell shows ordinary → prefiltered. Omitting `batch_size` keeps
the 128-row cap. At width 512 a one-shot call fits one direct command.
Smaller widths require multiple groups.

| Rows | Call | 128 | 256 | 512 |
|---:|---|---:|---:|---:|
| 1,000 | One-shot | 2.429 → 2.581 | 2.309 → 2.418 | 2.360 → 2.752 |
| 1,000 | Prepared | 1.874 → 1.876 | 1.544 → 1.633 | 1.690 → 1.516 |
| 10,000 | One-shot | 5.112 → 3.048 | 3.805 → 3.002 | 2.990 → 2.832 |
| 10,000 | Prepared | 4.297 → 2.375 | 2.969 → 1.995 | 2.749 → 1.847 |
| 50,000 | One-shot | 3.462 → 3.911 | 9.064 → 3.534 | 6.171 → 3.489 |
| 50,000 | Prepared | 2.792 → 2.945 | 8.474 → 2.627 | 5.460 → 2.511 |
| 100,000 | One-shot | 3.622 → 3.901 | 3.546 → 3.855 | 9.722 → 3.969 |
| 100,000 | Prepared | 2.972 → 3.228 | 3.034 → 2.827 | 9.146 → 2.793 |
| 1,000,000 | One-shot | 4.347 → 5.079 | 4.344 → 4.613 | 4.185 → 4.671 |
| 1,000,000 | Prepared | 3.837 → 4.182 | 3.626 → 3.832 | 3.434 → 3.795 |

## Erases

All three widths use the existing `DELETE … IN` strategy.

| Rows | Call | 128 | 256 | 512 |
|---:|---|---:|---:|---:|
| 1,000 | One-shot | 0.751 | 0.764 | 0.487 |
| 1,000 | Prepared | 0.588 | 0.416 | 0.436 |
| 10,000 | One-shot | 1.137 | 1.188 | 0.734 |
| 10,000 | Prepared | 0.833 | 0.646 | 0.569 |
| 50,000 | One-shot | 1.735 | 1.576 | 1.268 |
| 50,000 | Prepared | 1.384 | 1.134 | 1.107 |
| 100,000 | One-shot | 2.235 | 1.987 | 1.745 |
| 100,000 | Prepared | 1.769 | 1.531 | 1.440 |
| 1,000,000 | One-shot | 2.815 | 2.908 | 2.387 |
| 1,000,000 | Prepared | 2.590 | 2.158 | 2.138 |
