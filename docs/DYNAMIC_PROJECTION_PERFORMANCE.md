# C1 — Dynamic projection storage and lookup

## Implemented APIs

C1a and C1b are available on both backends. See the [API and lifetime
examples](DYNAMIC_PROJECTIONS.md) and [decision D044](DECISIONS.md#d044--checked-projection-slots-and-batch-ownership).

* **C1a** resolves a field once with `query.projection.locate(field)`.
  Owning rows check the saved position and the field identity. They
  fall back to a scan if the field moved. Reusing the slot costs no
  extra storage per row. Use `values()` to traverse in SELECT order.
* **C1b** adds `execute_batch(db, query)` for eager runtime projections.
  The batch owns the values and one inverse field map. Row views use
  that map for constant-time access. They expire when the batch moves,
  is replaced or is destroyed. Use `view.own()` to retain an independent
  copy when all alternatives are copyable. Ordinary `execute()` and
  `stream()` still return independently owning rows.
* **C1c** remains deferred. The [inline storage experiment](#what-the-measurements-mean)
  increased the size of every row and made vector growth more expensive.

The [shared benchmarks](../benchmarks/common/dynamic_results.hpp) run
with GCC 16.2. The [SQLite](benchmarks/sqlite-c1.md) and
[PostgreSQL](benchmarks/postgres-c1.md) reports give medians and
coefficients of variation for three repetitions per case. Reproduce
the runtime measurements with the [benchmark environment](BENCHMARKS.md).

```sh
./dev sqlite benchmark
./dev postgres benchmark
python3 benchmarks/report.py build/docker/sqlite-gcc-16.2/tools --runtime-only
python3 benchmarks/report.py build/docker/postgres-gcc-16.2/tools --runtime-only
```

### Lookup on owning rows

The `projection/fields` and `projection/slots` cases read every selected
field with `get_ref` across 2,048 predecoded rows in reverse declaration
order. A synthetic reader uses a scope of 32 integer fields and one
unselected string. The timer excludes SQL, decoding and slot resolution.
These are microseconds for the full loop in the SQLite memory run.
All three configurations exercise the same backend-independent lookup.

| Selected fields | Field lookup (µs) | Slot lookup (µs) |
|---:|---:|---:|
| 2 | 6.34 | 6.51 |
| 8 | 34.00 | 24.41 |
| 16 | 93.12 | 50.67 |
| 32 | 297.84 | 103.24 |

At two fields the difference is small and varies in direction across
runs. At 32 fields slots cut lookup time by 65%. The existing
`query/runtime` benchmark never reads individual fields after decoding.

### Eager materialization

The `projection/owning` and `projection/batch` cases use the same
prebuilt runtime query, bound limit on the primary key, ordering and
checked codecs. They time execution, materialization and destruction.
The harness checks all values outside the timer. These are medians for
100,000 rows, in milliseconds. The text field contains 49 bytes.

| Backend | Two integers, owning | Two integers, batch | Integer + text, owning | Integer + text, batch | Text time saved |
|---|---:|---:|---:|---:|---:|
| SQLite memory | 19.50 | 16.09 | 32.18 | 21.27 | 33.9% |
| SQLite file | 20.78 | 17.59 | 32.83 | 23.46 | 28.6% |
| PostgreSQL loopback | 31.77 | 25.92 | 43.05 | 37.08 | 13.9% |

PostgreSQL supplies the exact count through the existing SELECT request,
so the collector can reserve one buffer. SQLite steps rows into contiguous
blocks. The first starts at up to eight rows and grows on demand.
Blocks hold at most 256 rows and target 16 KiB of variants, with space
for at least one full row. Neither path executes a count query. The batch
still holds the entire result and individual strings can allocate.

A separate local probe repeated the two public APIs for 25 paired rounds,
shuffling their order after three warm-ups. The table shows the median
of the within-round time saved per row and the middle half of those
differences. Scalar C++ allocation counts come from a single warm-up
with an instrumented `operator new`. They exclude native C allocations.

| 100,000 rows | Saved ns/row | Middle 50% | Owning allocations | Batch allocations |
|---|---:|---:|---:|---:|
| SQLite memory, two integers | 40.7 | 35.1–48.7 | 100,024 | 512 |
| SQLite memory, integer + text | 93.7 | 69.5–103.1 | 200,024 | 100,512 |
| PostgreSQL, two integers | 34.7 | 25.4–43.5 | 100,014 | 15 |
| PostgreSQL, integer + text | 73.3 | 60.4–97.3 | 200,014 | 100,015 |

Small results show less consistent savings. At 1,000 integer pairs on
PostgreSQL the middle half ranged from a 14 ns/row penalty to a 43.5
ns/row saving. Single-row timings show no consistent advantage. Choose
the ownership model first for these sizes.

## Initial investigation

The following measurements used temporary prototypes before C1a and C1b.
They explain the storage choices. The results above cover the public APIs.

### Original owning path

[Both backends](../include/refql/query.hpp) use the same dynamic
projection decoder. The [decoder](../include/refql/query/dynamic_projection.hpp)
already reserves the selected width once per row. It uses a static table
of checked readers and [constant-time offsets](../include/refql/query/scope.hpp)
for fields from different sources. Each selected value is an owning
variant. Its index identifies the persisted field even when several
fields share the same type.

There are two separate costs.

* Each row allocates a vector for its variants. Text and BLOB payloads
  can allocate separately. This cost appears even when the caller
  never looks up a field.
* [Named access](../include/refql/query/dynamic_row.hpp) scans those
  variants. Reading all fields separately takes quadratic work in the
  selected width. Iterating `values()` already takes linear work.

The standard `query/runtime` benchmark measures only materialization
and destruction. It cannot measure a lookup improvement.

### Lookup experiment

The temporary test decoded 2,048 rows through the existing dynamic
projection with a synthetic reader. Fields were selected in reverse
order from a scope with 32 integers and a string. Every selected field
was an integer. The string alternative made each variant 40 bytes.
The benchmark compared runtime `get_ref(field)`, a checked position
resolved once, and iteration over `values()`. Each access consumed
the variant address and index. No SQL, field resolution or payload
copy was timed. Numbers are median ns per row over 41 shuffled rounds
following three warm-ups.

| Selected fields | Last field | Last via position | All fields | All via positions | Iterate values |
|---:|---:|---:|---:|---:|---:|
| 2 | 1.65 | 1.54 | 2.95 | 2.89 | 0.65 |
| 4 | 1.89 | 1.53 | 5.60 | 5.60 | 1.01 |
| 8 | 2.43 | 1.53 | 16.38 | 11.17 | 1.79 |
| 16 | 6.35 | 1.54 | 45.89 | 22.71 | 6.42 |
| 32 | 20.82 | 1.57 | 145.66 | 46.70 | 19.63 |

### Storage experiment

Temporary C++26 probes used GCC 16.2, `-O3 -DNDEBUG -freflection`, the
[standard fixture](../benchmarks/common/workloads.hpp), in-memory SQLite
3.46.1 and PostgreSQL 17.12 over isolated Docker loopback. Each query
selected two fields in ascending key order with a bound upper limit.
Warm-ups checked every value and its position. Each shape ran three
warm-ups and 25 measured rounds with the seven paths shuffled within
each round. Timings included execution, checked decoding, materialization
and destruction. Query construction and validation of the finished
rows were outside the timer.

All dynamic paths used the same field alternatives and checked codecs.
The experiments varied the storage and ownership of the output. The
tuple is a reference for a selection known at compile time. The table
shows median milliseconds for 100,000 rows. Text was a 49-byte string.

| Output | SQLite int + text | PostgreSQL int + text | SQLite two ints | PostgreSQL two ints |
|---|---:|---:|---:|---:|
| Typed tuple | 22.18 | 34.47 | 15.85 | 25.13 |
| Owning dynamic rows | 29.00 | 39.43 | 20.65 | 28.53 |
| Two inline slots | 25.71 | 35.91 | 19.74 | 27.00 |
| Three inline slots | 27.76 | 36.56 | 22.19 | 27.37 |
| One flat buffer | 23.95 | 34.84 | 18.82 | 25.87 |
| Result-owned blocks of 256 rows | 22.05 | 34.54 | 17.28 | 25.96 |
| Individually retainable rows sharing blocks | 24.04 | 35.77 | 19.35 | 26.64 |

#### What the measurements mean

* **Inline storage** used `std::inplace_vector` with capacity fixed in
  the probe. GCC reported `__cpp_lib_inplace_vector == 202603`. A 24-byte
  row grew to 88 or 128 bytes. Even the two-integer projection used
  40-byte variants because the scope includes a string. SQLite grows
  the outer vector as it steps. For the text projection, cumulative
  allocation requests rose from 19.3 MB to 28.1 MB with two inline
  slots, despite eliminating one allocation per row. Three inline slots
  took 38.6 MB. A general implementation would also need an overflow
  strategy for wider selections.
* **Result-owned storage** appended directly to flat or segmented
  buffers and exposed each row as a borrowed span. It avoided building
  a separate vector of owning rows. The block variant reduced scalar
  C++ allocation calls from 200,024 to 100,407 on SQLite and 200,014
  to 100,405 on PostgreSQL for the text projection. Each string still
  allocated. For two integers the counts dropped from 100,024 to 407
  and 100,014 to 405 respectively. The counts come from a separate
  warm-up with a scalar `operator new` counter. They exclude native C
  allocations and the bytes describe cumulative requests, not peak memory.
* **Shared blocks** used a decoder local to each execution. It grew
  block capacity from eight rows up to 256 and handed out aliasing
  shared pointers to disjoint slices. Retaining one row can keep the
  entire block and its payloads alive. The timings cover materialization
  and destruction. Copying, independent moves, custom value lifetimes
  and partial decode failures would need additional verification.
* **Small results** need special care. Allocating a full block for one
  SQLite row requested 20,915 bytes versus 515 for an owning row. For 1,000 rows
  with text, blocks reduced SQLite time from 253.7 to 219.3 µs.
  PostgreSQL went from 402.4 to 383.7 µs with overlapping ranges.
  Treat the large-result gains as specific to these shapes.
