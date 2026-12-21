# B12 — PostgreSQL lateral lookups

For 512 mixed keys in one group on 100,000 rows, lateral lookup reduced
prepared time from **5.804 to 0.928 ms** and one-shot time from **6.206
to 1.678 ms**. The ordinary join at width 256 was equally competitive
at 0.916 and 1.528 ms. At 1,000 rows the same 512-key prepared comparison
favored the ordinary join, 0.549 versus 0.808 ms. At one million rows
both strategies used the index at all three widths.

## Choosing a strategy

Start with ordinary [bulk lookups](CRUD.md#bulk-lookups). If a
representative group scans a large table, compare a smaller group with
`refql::postgres::lateral_lookup{}` at the original width. A smaller
group can restore index scans but adds round trips. Lateral lookups
allow larger groups while asking PostgreSQL to match each input key
separately within one statement. They depend on efficient key access.
Without a usable index the inner query could scan the table for each key.

```cpp
auto options = refql::postgres::lateral_lookup{} | refql::batch_size{512};
auto rows = refql::find_many<note>(db, ids, options);
auto plan = refql::prepare_find_many<note>(db, ids.size(), options);
```

Omitting `batch_size` keeps the 128-key cap with either strategy.
`batch_size{}` requests PostgreSQL's preference of 512 keys.
The [renderer](../src/postgres/crud.cpp) uses `LEFT JOIN LATERAL`
and `ORDER BY wanted.pos` to preserve misses, duplicate inputs and
ordering. `LIMIT 2` lets a second match expose a broken uniqueness
assumption. The usual count check rejects the group. No plan inspection,
transaction or retry is added to library calls.

## Plans

The benchmark captured generic plans for the actual prepared statements
using `EXPLAIN (GENERIC_PLAN, COSTS OFF)` outside timing. The table shows
how each plan accessed the entity table. The lateral plans used a nested
loop and a limit over the primary key index. The ordinary plans depended
on both row count and group width. Timed calls used PostgreSQL's normal
planner settings, so a custom plan could differ.

| Table rows | Ordinary 128 | Ordinary 256 | Ordinary 512 | Lateral, all widths |
|---:|---|---|---|---|
| 1,000 | Sequential | Sequential | Sequential | Index |
| 10,000 | Sequential | Sequential | Sequential | Index |
| 50,000 | Index | Sequential | Sequential | Index |
| 100,000 | Index | Index | Sequential | Index |
| 1,000,000 | Index | Index | Index | Index |

Every sequential scan here was part of a hash join. The index scans
were part of nested loops.

## Timings

Each cell gives **ordinary join → lateral lookup** in median milliseconds
per complete call. Column headings are keys per statement. At 512 keys,
width 512 enables a direct one-shot command. Smaller widths require
multiple groups. Prepared timings exclude initial preparation.

### 512 mixed keys

| Table rows | Call | 128 | 256 | 512 |
|---:|---|---:|---:|---:|
| 1,000 | One-shot | 1.623 → 1.548 | 1.300 → 1.519 | 1.140 → 1.417 |
| 1,000 | Prepared | 0.827 → 0.930 | 0.616 → 0.813 | 0.549 → 0.808 |
| 10,000 | One-shot | 3.344 → 1.614 | 2.144 → 1.473 | 1.643 → 1.459 |
| 10,000 | Prepared | 2.488 → 1.129 | 1.393 → 0.890 | 1.027 → 0.840 |
| 50,000 | One-shot | 1.714 → 1.731 | 5.729 → 1.691 | 3.621 → 1.492 |
| 50,000 | Prepared | 0.984 → 1.098 | 4.995 → 0.980 | 3.010 → 0.899 |
| 100,000 | One-shot | 1.732 → 1.691 | 1.528 → 1.670 | 6.206 → 1.678 |
| 100,000 | Prepared | 1.039 → 1.110 | 0.916 → 0.969 | 5.804 → 0.928 |
| 1,000,000 | One-shot | 2.101 → 2.006 | 1.701 → 1.781 | 1.783 → 1.861 |
| 1,000,000 | Prepared | 1.235 → 1.659 | 1.303 → 1.099 | 1.143 → 1.076 |

### 2,048 mixed keys

| Table rows | Call | 128 | 256 | 512 |
|---:|---|---:|---:|---:|
| 1,000 | One-shot | 4.170 → 4.405 | 3.554 → 4.457 | 3.285 → 4.453 |
| 1,000 | Prepared | 3.228 → 3.628 | 2.384 → 3.085 | 1.889 → 2.928 |
| 10,000 | One-shot | 10.587 → 5.558 | 7.473 → 4.632 | 5.162 → 4.780 |
| 10,000 | Prepared | 10.486 → 3.768 | 6.211 → 3.532 | 3.749 → 3.273 |
| 50,000 | One-shot | 5.269 → 5.893 | 23.205 → 5.154 | 14.738 → 4.880 |
| 50,000 | Prepared | 4.306 → 4.177 | 21.927 → 3.771 | 12.624 → 3.470 |
| 100,000 | One-shot | 5.842 → 5.484 | 5.127 → 5.535 | 23.438 → 5.335 |
| 100,000 | Prepared | 4.269 → 4.641 | 3.830 → 4.074 | 22.480 → 3.650 |
| 1,000,000 | One-shot | 7.035 → 7.223 | 7.045 → 7.293 | 6.934 → 7.137 |
| 1,000,000 | Prepared | 6.078 → 6.338 | 5.445 → 6.354 | 4.954 → 5.314 |

### 512 consecutive hits

| Table rows | Call | 128 | 256 | 512 |
|---:|---|---:|---:|---:|
| 1,000 | One-shot | 1.360 → 1.526 | 1.230 → 1.578 | 1.121 → 1.410 |
| 1,000 | Prepared | 0.772 → 0.970 | 0.617 → 0.854 | 0.599 → 0.797 |
| 10,000 | One-shot | 2.958 → 1.546 | 2.057 → 1.509 | 1.576 → 1.399 |
| 10,000 | Prepared | 2.408 → 0.951 | 1.414 → 0.801 | 1.095 → 0.845 |
| 50,000 | One-shot | 1.475 → 1.560 | 6.013 → 1.524 | 3.624 → 1.360 |
| 50,000 | Prepared | 0.923 → 0.842 | 5.105 → 0.867 | 3.097 → 0.854 |
| 100,000 | One-shot | 1.521 → 1.483 | 1.412 → 1.508 | 6.246 → 1.366 |
| 100,000 | Prepared | 0.848 → 0.959 | 0.866 → 0.815 | 5.648 → 0.830 |
| 1,000,000 | One-shot | 1.548 → 1.541 | 1.450 → 1.523 | 1.413 → 1.435 |
| 1,000,000 | Prepared | 0.967 → 1.047 | 0.842 → 0.910 | 0.840 → 0.936 |

### 512 misses

| Table rows | Call | 128 | 256 | 512 |
|---:|---|---:|---:|---:|
| 1,000 | One-shot | 1.339 → 1.252 | 1.101 → 1.147 | 1.004 → 1.184 |
| 1,000 | Prepared | 0.633 → 0.627 | 0.503 → 0.601 | 0.411 → 0.550 |
| 10,000 | One-shot | 2.966 → 1.393 | 2.065 → 1.144 | 1.532 → 1.134 |
| 10,000 | Prepared | 2.262 → 0.688 | 1.296 → 0.590 | 0.929 → 0.569 |
| 50,000 | One-shot | 1.268 → 1.237 | 5.799 → 1.187 | 3.565 → 1.101 |
| 50,000 | Prepared | 0.578 → 0.674 | 5.076 → 0.558 | 2.981 → 0.594 |
| 100,000 | One-shot | 1.196 → 1.300 | 1.089 → 1.090 | 6.146 → 1.114 |
| 100,000 | Prepared | 0.638 → 0.717 | 0.481 → 0.605 | 5.627 → 0.625 |
| 1,000,000 | One-shot | 1.202 → 1.279 | 1.172 → 1.196 | 1.120 → 1.148 |
| 1,000,000 | Prepared | 0.776 → 0.714 | 0.627 → 0.637 | 0.624 → 0.592 |

## Reproducing the comparison

Run `./dev postgres benchmark-lookup` on an idle machine. The
[fixture](../benchmarks/postgres/lookups.cpp) creates and analyzes an
indexed table for each size in a transaction and rolls it back afterward.
Each row has an integer primary key, an integer team ID and an owning
string. Mixed inputs use seeded random keys, a miss every eleventh
position starting with the first, and repeated keys. Consecutive hits
start at key 1. Misses are consecutive keys above the largest stored ID.

Each case verifies the full ordered result before timing. The 240 cases
use seven randomly interleaved repetitions of ten calls each. Each
repetition reuses its inputs on a warm database. The run used GCC 16.2
Release, Google Benchmark 1.9.1, libpq and PostgreSQL 17.12 on Docker
loopback. Network latency, cold pages, table layout and statistics can
change the trade-off. The JSON files with plans and timing aggregates
are under `build/docker/postgres-gcc-16.2/tools/benchmark-lookup/`.
