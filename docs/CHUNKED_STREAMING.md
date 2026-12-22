# P7 — PostgreSQL chunked streaming

For 100,000 small rows, [`postgres::chunked{64}`](STREAMING.md#postgresql-chunked-streaming)
reduced client CPU time by **29–37%** versus the default single-row
path across both runs. Elapsed time for owning streams showed no
consistent improvement. Borrowed scans took **19–29% longer** despite
using less client CPU. Prefer single-row mode for latency-sensitive work.
Consider chunking when client CPU limits sustained scans. The
[P7f follow-up](#p7f--active-waiting) measures an opt-in alternative
for latency-sensitive local scans.

For 64 KiB BLOBs, the prepared owning scan at width 64 delayed the first
row from 112–125 µs to about 1.9 ms and raised peak client memory from
9 MiB to about 12.6 MiB. Client CPU time varied substantially between runs.
The single-row default remains useful for large payloads and early stops.

## Measurements

Each pair shows run 1 / run 2. Width 1 omits the policy. Each wider case
uses the public policy at execution. The prepared cases exclude statement
preparation. Time to first row includes opening the stream and decoding
the first row. Peak resident memory covers the entire client process,
measured separately for each prepared case.

### 100,000 rows with 32-byte BLOBs

| Call | Output | Rows per result | Elapsed ms | Client CPU ms | First row µs | Peak MiB |
|---|---|---:|---:|---:|---:|---:|
| One-shot | Owning | 1 | 24.46 / 24.13 | 24.18 / 23.96 | 228 / 220 | — |
| One-shot | Owning | 16 | 24.17 / 24.66 | 16.86 / 17.04 | 192 / 220 | — |
| One-shot | Owning | 64 | 24.21 / 24.33 | 15.91 / 16.14 | 190 / 201 | — |
| One-shot | Owning | 256 | 24.68 / 24.33 | 15.38 / 15.29 | 247 / 237 | — |
| One-shot | Owning | 1024 | 24.07 / 23.99 | 14.95 / 15.21 | 464 / 480 | — |
| One-shot | Borrowed | 1 | 21.55 / 21.03 | 21.25 / 20.85 | 244 / 221 | — |
| One-shot | Borrowed | 16 | 26.81 / 27.76 | 15.86 / 16.02 | 195 / 199 | — |
| One-shot | Borrowed | 64 | 27.66 / 27.15 | 14.91 / 14.71 | 231 / 198 | — |
| One-shot | Borrowed | 256 | 24.60 / 25.30 | 13.53 / 13.13 | 254 / 270 | — |
| One-shot | Borrowed | 1024 | 25.01 / 25.47 | 13.35 / 14.48 | 459 / 454 | — |
| Prepared | Owning | 1 | 25.47 / 23.95 | 25.36 / 23.84 | 150 / 149 | 8.9 / 8.9 |
| Prepared | Owning | 16 | 24.44 / 24.69 | 16.58 / 16.74 | 119 / 115 | 8.9 / 9.0 |
| Prepared | Owning | 64 | 23.29 / 24.22 | 15.96 / 16.42 | 147 / 138 | 8.9 / 9.0 |
| Prepared | Owning | 256 | 24.39 / 24.12 | 15.24 / 15.40 | 169 / 161 | 9.0 / 9.0 |
| Prepared | Owning | 1024 | 23.14 / 23.04 | 15.24 / 15.17 | 389 / 375 | 9.0 / 9.0 |
| Prepared | Borrowed | 1 | 21.67 / 22.74 | 21.57 / 22.64 | 136 / 155 | 9.0 / 8.9 |
| Prepared | Borrowed | 16 | 26.61 / 27.25 | 16.15 / 16.18 | 118 / 118 | 9.1 / 8.9 |
| Prepared | Borrowed | 64 | 26.79 / 27.01 | 14.78 / 15.44 | 125 / 144 | 8.8 / 8.8 |
| Prepared | Borrowed | 256 | 24.97 / 24.87 | 13.07 / 13.25 | 167 / 172 | 8.9 / 9.0 |
| Prepared | Borrowed | 1024 | 25.17 / 24.24 | 13.38 / 13.75 | 385 / 384 | 9.0 / 9.1 |

### 256 rows with 64 KiB BLOBs

| Call | Output | Rows per result | Elapsed ms | Client CPU ms | First row µs | Peak MiB |
|---|---|---:|---:|---:|---:|---:|
| One-shot | Owning | 1 | 6.90 / 7.08 | 3.28 / 2.96 | 163 / 196 | — |
| One-shot | Owning | 16 | 6.93 / 6.77 | 3.45 / 3.45 | 600 / 636 | — |
| One-shot | Owning | 64 | 7.14 / 6.84 | 3.81 / 6.29 | 1,950 / 1,753 | — |
| One-shot | Owning | 256 | 9.10 / 8.85 | 5.00 / 8.41 | 7,965 / 6,572 | — |
| One-shot | Owning | 1024 | 9.19 / 8.97 | 4.94 / 8.68 | 7,645 / 6,985 | — |
| One-shot | Borrowed | 1 | 7.35 / 6.73 | 2.74 / 2.64 | 185 / 176 | — |
| One-shot | Borrowed | 16 | 7.03 / 7.06 | 2.86 / 2.89 | 622 / 598 | — |
| One-shot | Borrowed | 64 | 7.06 / 6.44 | 3.86 / 5.95 | 1,750 / 1,670 | — |
| One-shot | Borrowed | 256 | 7.24 / 7.94 | 4.34 / 7.39 | 7,180 / 6,685 | — |
| One-shot | Borrowed | 1024 | 7.63 / 7.59 | 3.99 / 7.18 | 7,297 / 6,644 | — |
| Prepared | Owning | 1 | 6.89 / 6.58 | 3.02 / 2.82 | 112 / 125 | 9.0 / 9.0 |
| Prepared | Owning | 16 | 6.53 / 6.55 | 3.13 / 3.08 | 530 / 502 | 9.7 / 9.7 |
| Prepared | Owning | 64 | 7.35 / 7.75 | 3.88 / 7.29 | 1,882 / 1,859 | 12.6 / 12.7 |
| Prepared | Owning | 256 | 8.97 / 8.91 | 4.83 / 8.59 | 7,816 / 6,793 | 24.8 / 24.8 |
| Prepared | Owning | 1024 | 8.30 / 8.74 | 5.38 / 8.38 | 6,982 / 6,546 | 24.7 / 24.6 |
| Prepared | Borrowed | 1 | 6.69 / 6.97 | 2.80 / 2.75 | 116 / 127 | 8.9 / 9.0 |
| Prepared | Borrowed | 16 | 6.84 / 6.95 | 2.78 / 3.16 | 506 / 523 | 9.6 / 9.6 |
| Prepared | Borrowed | 64 | 6.98 / 6.78 | 3.23 / 6.41 | 1,664 / 1,728 | 12.6 / 12.5 |
| Prepared | Borrowed | 256 | 7.42 / 7.46 | 3.81 / 7.08 | 7,344 / 6,283 | 24.7 / 24.6 |
| Prepared | Borrowed | 1024 | 7.81 / 7.63 | 3.67 / 7.24 | 7,498 / 6,394 | 24.6 / 24.6 |

## P7f — Active waiting

On the 100,000-row fixture, prepared borrowed scans with
[`chunked{64} | active_wait{12us}`](STREAMING.md#active-waiting-between-chunks)
took **28–30% less elapsed time** than blocking at the same chunk size.
Client CPU time increased by 26–30%. Compared with the single-row
default, elapsed time fell by 9–14% and client CPU time fell by 14–16%.
Increasing the budget to 20 µs gave no consistent additional benefit.

### Prepared borrowed scans of small rows

| Rows / active budget | Elapsed ms | Client CPU ms | First row µs |
|---|---:|---:|---:|
| Single row | 21.98 / 22.51 | 21.87 / 22.38 | 148 / 141 |
| 64 / blocking | 27.59 / 27.76 | 14.46 / 14.99 | 112 / 133 |
| 64 / 1 µs | 26.61 / 27.33 | 15.75 / 15.37 | 134 / 121 |
| 64 / 4 µs | 24.98 / 24.55 | 16.92 / 16.78 | 115 / 128 |
| 64 / 12 µs | 19.90 / 19.45 | 18.85 / 18.85 | 130 / 120 |
| 64 / 20 µs | 19.89 / 20.13 | 19.12 / 19.31 | 121 / 129 |

### Whole scan elapsed time in milliseconds

| Fixture | Call | Output | Single row | 64 / blocking | 64 / 12 µs |
|---|---|---|---:|---:|---:|
| Small | One-shot | Owning | 25.33 / 25.73 | 24.36 / 24.54 | 19.51 / 20.26 |
| Small | One-shot | Borrowed | 21.29 / 21.98 | 27.98 / 28.80 | 20.34 / 19.69 |
| Small | Prepared | Owning | 25.81 / 24.95 | 24.55 / 25.65 | 19.69 / 20.12 |
| Small | Prepared | Borrowed | 21.98 / 22.51 | 27.59 / 27.76 | 19.90 / 19.45 |
| BLOB | One-shot | Owning | 7.03 / 7.14 | 8.44 / 8.11 | 7.23 / 6.79 |
| BLOB | One-shot | Borrowed | 6.88 / 6.82 | 7.49 / 7.53 | 7.34 / 7.06 |
| BLOB | Prepared | Owning | 7.00 / 6.79 | 7.94 / 7.11 | 7.82 / 6.62 |
| BLOB | Prepared | Borrowed | 7.48 / 6.71 | 7.26 / 7.25 | 7.53 / 7.67 |

For the 64 KiB BLOB fixture, active waiting gave no consistent improvement
over single-row mode. Prepared borrowed peak client memory was 12.7 MiB
with active waiting, 12.6–12.8 MiB with ordinary chunks and 9.0–9.1 MiB
in single-row mode.

The two follow-up runs use the fixtures and method below. Each pair
shows the medians from those runs. Within each run, the blocking and
active cases were randomly interleaved. The driver checks for new data
only between chunks. The first-row measurements include normal variation
in server and client scheduling. A microsecond budget applies separately
to each chunk boundary and can add up across a long scan.

The [benchmark](../benchmarks/postgres/stream.cpp) now includes the
original 40 cases plus 32 at width 64 with active budgets of 1, 4,
12 and 20 µs. The memory pass includes the 12 µs setting. All timings
here use a local server. Results on remote connections are unknown.

## Reproduction

Run `./dev postgres benchmark-stream` twice. Copy the files under
`build/docker/postgres-gcc-16.2/tools/benchmark-stream/` before repeating.
Each run starts a new PostgreSQL 17.12 server on Docker loopback. The
client uses libpq 17.12, GCC 16.2 Release and Google Benchmark 1.9.1.

The [fixture](../benchmarks/postgres/stream.cpp) loads data server-side,
disables compression for the binary column and runs `ANALYZE`. Rows
contain an integer ID, a 48-byte label that is NULL on every third row
and a binary payload. Each scan checks the row count and a checksum of
IDs and lengths. It does not traverse the BLOB in application code.
Measurements include transfer, decoding, consumption and cleanup.
The server is outside the measured client process.

Timings are medians of nine randomly interleaved repetitions of three
full scans per case after an untimed warm-up. First-row times are medians
of the three-scan averages. Each memory measurement uses a fresh process
and the same workload with one repetition. Small RSS differences can
reflect process startup variation.
