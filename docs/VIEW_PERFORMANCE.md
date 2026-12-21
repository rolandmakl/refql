# Borrowed view benchmarks

For the **BLOB hashing** example, switching from eager materialization
to either streaming path made the biggest difference. Borrowing removed
the copy into a C++ byte vector, but hashing still read every byte and
PostgreSQL still transferred it. The two streaming paths were close on
file-backed SQLite and PostgreSQL. Small records showed the most
consistent advantage for borrowed views across the three storage modes.

## Results

Median wall time in **milliseconds per full scan**, shown as run 1 / run 2.
The last column divides the owning stream time by the borrowed time
within each run. Ratios above 1 favor borrowing.

| Storage | Work | Eager | Owning stream | Borrowed | Stream / borrowed |
|---|---|---:|---:|---:|---:|
| SQLite memory | Small | 1.010 / 0.983 | 0.966 / 0.937 | 0.764 / 0.765 | 1.26× / 1.23× |
| SQLite memory | Inspect | 3.383 / 3.155 | 0.659 / 0.677 | 0.436 / 0.459 | 1.51× / 1.47× |
| SQLite memory | Hash | 4.305 / 4.318 | 1.768 / 1.751 | 1.616 / 1.669 | 1.09× / 1.05× |
| SQLite memory | Retain | 3.729 / 3.155 | 0.789 / 0.563 | 0.786 / 0.433 | 1.00× / 1.30× |
| SQLite file | Small | 0.979 / 0.968 | 0.926 / 0.942 | 0.770 / 0.789 | 1.20× / 1.19× |
| SQLite file | Inspect | 4.710 / 3.954 | 1.625 / 1.459 | 1.668 / 1.201 | 0.97× / 1.22× |
| SQLite file | Hash | 5.586 / 5.085 | 2.752 / 2.536 | 2.749 / 2.679 | 1.00× / 0.95× |
| SQLite file | Retain | 4.270 / 4.003 | 1.563 / 1.517 | 1.384 / 1.321 | 1.13× / 1.15× |
| PostgreSQL | Small | 1.387 / 1.482 | 1.238 / 1.267 | 1.046 / 1.121 | 1.18× / 1.13× |
| PostgreSQL | Inspect | 7.639 / 7.663 | 3.926 / 3.797 | 3.943 / 4.052 | 1.00× / 0.94× |
| PostgreSQL | Hash | 9.194 / 8.602 | 3.109 / 3.334 | 3.472 / 3.281 | 0.90× / 1.02× |
| PostgreSQL | Retain | 7.945 / 7.959 | 3.703 / 3.809 | 3.863 / 3.797 | 0.96× / 1.00× |

Several cases were noisy. For example, the coefficient of variation
for file-backed SQLite inspection reached 40% for the owning stream.
Even hashing had 11–19% variation on PostgreSQL. Treat small differences
and changes in ranking between runs as inconclusive. The PostgreSQL
client and server shared the same machine.

## What was measured

The [fixture](../benchmarks/common/views.hpp) uses full records with
an integer ID, a nullable label and a BLOB containing deterministic
pseudo-random bytes. One in three labels is NULL. Each workload executes
the same one-shot SELECT with `execute`, `stream` or `for_each_view`.

* **Small** scans 4,096 rows with short labels and 32-byte BLOBs.
* **Inspect** scans 128 rows with longer labels and 64 KiB BLOBs, totaling
  8 MiB. Both inspection workloads sum IDs and lengths without traversing
  the payload in application code.
* **Hash** also computes `std::hash<std::string_view>` on all bytes of
  each large BLOB. This is a throughput workload with a non-cryptographic hash.
* **Retain** inspects the large rows and keeps one in sixteen. Owning
  paths move eight records. The borrowed path calls `refql::own` on
  those eight, copying 512 KiB of binary data.

Both runs used nine randomly interleaved repetitions of five scans per
case. The fixture loads the rows in a transaction and checks the result
and retained rows before timing. Timings include query execution, decoding,
consumption, cleanup and destruction of the scan result. Setup, validation
and rollback are excluded. The scans revisit recently loaded data.
PostgreSQL uses buffered results for eager reads and single-row mode for
the other paths.

The [SQLite](../tests/query/views.cpp) and [PostgreSQL](../tests/postgres/views.cpp)
tests compare the borrowed addresses with native row accessors. Avoiding
the C++ payload copy does not eliminate driver or database allocations.
These benchmarks measure elapsed time. They do not count allocations.

## Reproduction

Release build with GCC 16.2, Google Benchmark 1.9.1, SQLite 3.46.1
and PostgreSQL 17.12 with libpq 17.12 over local TCP. Follow the
[benchmark setup](BENCHMARKS.md#running-the-suite) with a disposable
PostgreSQL database, then run each command twice from the build directory.

```sh
set -- --benchmark_filter='^views/' --benchmark_enable_random_interleaving=true \
       --benchmark_repetitions=9 --benchmark_report_aggregates_only=true
benchmarks/bench_sqlite memory "$@"
benchmarks/bench_sqlite file "$@"
benchmarks/bench_postgres server "$@"
```
