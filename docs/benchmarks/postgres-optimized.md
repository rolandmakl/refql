# PostgreSQL measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Server

Server 170012, libpq 170012. Google Benchmark v1.9.1, 2026-12-19T10:54:12+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 9092 |
| eager | 31564 |
| stream | 9280 |
| first | 9332 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 124.78882 | 12.9% |
| scan/native/once/1000 | 405.33517 | 2.1% |
| scan/native/once/100000 | 36,716.03 | 4.9% |
| wide/native/once | 1,490.51944 | 5.5% |
| miss/native/once | 59.43179 | 5.2% |
| hit/native/once | 60.01146 | 1.5% |
| insert/native/once/1 | 1,294.86785 | 22.7% |
| insert/native/once/100 | 7,459.56033 | 19.6% |
| insert/native/once/1000 | 56,504.957 | 6.6% |
| insert/native/once/10000 | 695,995.446 | 2.9% |
| autocommit/native/once/20 | 24,640.791 | 5.1% |
| generated/native/once/100 | 7,953.09167 | 6.0% |
| update/native/once/1 | 1,335.15815 | 3.0% |
| erase/native/once/1 | 1,350.24785 | 7.9% |
| update/native/once/100 | 8,285.088 | 7.3% |
| erase/native/once/100 | 7,825.748 | 12.8% |
| scan/driver/once/100 | 144.08461 | 16.7% |
| scan/driver/once/1000 | 485.75685 | 4.1% |
| scan/driver/once/100000 | 42,523.072 | 1.7% |
| wide/driver/once | 1,666.27441 | 2.6% |
| miss/driver/once | 67.72588 | 5.5% |
| hit/driver/once | 68.01221 | 9.5% |
| insert/driver/once/1 | 1,337.2237 | 15.1% |
| insert/driver/once/100 | 9,354.42 | 7.3% |
| insert/driver/once/1000 | 77,848.149 | 25.2% |
| insert/driver/once/10000 | 664,209.465 | 12.8% |
| autocommit/driver/once/20 | 23,657.02 | 8.2% |
| generated/driver/once/100 | 7,315.373 | 3.5% |
| update/driver/once/1 | 1,315.74795 | 6.0% |
| erase/driver/once/1 | 1,484.55585 | 13.1% |
| update/driver/once/100 | 13,822.152 | 1.6% |
| erase/driver/once/100 | 13,109.29033 | 3.9% |
| scan/mapping/once/100 | 178.57135 | 5.9% |
| scan/mapping/once/1000 | 491.33962 | 12.5% |
| scan/mapping/once/100000 | 43,084.136 | 3.8% |
| wide/mapping/once | 1,715.60547 | 1.3% |
| miss/mapping/once | 66.83006 | 2.3% |
| hit/mapping/once | 68.54031 | 2.6% |
| insert/mapping/once/1 | 1,323.31195 | 5.7% |
| insert/mapping/once/100 | 8,042.11433 | 11.2% |
| insert/mapping/once/1000 | 68,933.465 | 4.8% |
| insert/mapping/once/10000 | 661,406.492 | 6.7% |
| autocommit/mapping/once/20 | 29,815.327 | 20.1% |
| scan/native/reuse/100 | 75.05688 | 13.5% |
| scan/native/reuse/1000 | 393.46296 | 10.0% |
| scan/native/reuse/100000 | 42,654.569 | 2.3% |
| wide/native/reuse | 1,460.08418 | 5.1% |
| miss/native/reuse | 45.05531 | 1.5% |
| hit/native/reuse | 48.93041 | 1.1% |
| insert/native/reuse/1 | 1,335.80795 | 4.0% |
| insert/native/reuse/100 | 8,291.88867 | 18.9% |
| insert/native/reuse/1000 | 49,248.355 | 4.9% |
| insert/native/reuse/10000 | 498,239.567 | 4.1% |
| autocommit/native/reuse/20 | 26,666.295 | 32.3% |
| generated/native/reuse/100 | 7,032.932 | 20.8% |
| update/native/reuse/1 | 1,279.16715 | 3.8% |
| erase/native/reuse/1 | 1,269.96365 | 3.4% |
| update/native/reuse/100 | 5,726.26267 | 3.6% |
| erase/native/reuse/100 | 5,538.548 | 7.5% |
| scan/driver/reuse/100 | 117.2843 | 10.5% |
| scan/driver/reuse/1000 | 518.83957 | 9.6% |
| scan/driver/reuse/100000 | 41,711.778 | 3.0% |
| wide/driver/reuse | 1,762.42029 | 6.4% |
| miss/driver/reuse | 42.43176 | 28.0% |
| hit/driver/reuse | 39.45519 | 3.5% |
| insert/driver/reuse/1 | 1,276.8686 | 6.5% |
| insert/driver/reuse/100 | 7,066.91967 | 9.8% |
| insert/driver/reuse/1000 | 61,306.599 | 16.1% |
| insert/driver/reuse/10000 | 467,689.51 | 3.6% |
| autocommit/driver/reuse/20 | 24,538.763 | 3.9% |
| generated/driver/reuse/100 | 10,294.63967 | 0.6% |
| update/driver/reuse/1 | 1,476.7164 | 5.1% |
| erase/driver/reuse/1 | 1,487.22755 | 6.2% |
| update/driver/reuse/100 | 10,917.09867 | 3.0% |
| erase/driver/reuse/100 | 9,771.739 | 2.3% |
| scan/mapping/reuse/100 | 163.07734 | 7.3% |
| scan/mapping/reuse/1000 | 519.39332 | 6.0% |
| scan/mapping/reuse/100000 | 41,798.678 | 1.9% |
| wide/mapping/reuse | 1,657.44488 | 3.3% |
| miss/mapping/reuse | 41.32128 | 7.7% |
| hit/mapping/reuse | 45.39503 | 17.9% |
| insert/mapping/reuse/1 | 1,428.83275 | 20.1% |
| insert/mapping/reuse/100 | 5,772.35833 | 6.9% |
| insert/mapping/reuse/1000 | 45,800.443 | 6.1% |
| insert/mapping/reuse/10000 | 473,366.429 | 6.6% |
| autocommit/mapping/reuse/20 | 22,762.113 | 13.2% |
| scan/api/once/100 | 119.48237 | 6.4% |
| scan/api/once/1000 | 485.85202 | 1.6% |
| scan/api/once/100000 | 51,747.374 | 5.0% |
| miss/api/once | 60.92654 | 2.8% |
| hit/api/once | 68.19215 | 9.5% |
| insert/api/once/1 | 1,387.1067 | 8.3% |
| insert/api/once/100 | 7,275.45633 | 10.5% |
| insert/api/once/1000 | 64,316.637 | 5.9% |
| insert/api/once/10000 | 639,420.965 | 2.2% |
| autocommit/api/once/20 | 25,486.605 | 6.9% |
| generated/api/once/100 | 8,089.077 | 8.0% |
| update/api/once/1 | 1,316.4416 | 2.1% |
| erase/api/once/1 | 1,351.32335 | 4.2% |
| update/api/once/100 | 8,853.52733 | 23.4% |
| erase/api/once/100 | 7,266.669 | 17.8% |
| miss/api/reuse | 48.29046 | 16.4% |
| hit/api/reuse | 51.46441 | 7.6% |
| insert/api/reuse/1 | 1,379.66725 | 11.5% |
| insert/api/reuse/100 | 6,264.871 | 24.8% |
| insert/api/reuse/1000 | 74,468.235 | 16.3% |
| insert/api/reuse/10000 | 455,094.004 | 10.2% |
| autocommit/api/reuse/20 | 22,284.271 | 7.8% |
| generated/api/reuse/100 | 6,364.32233 | 5.2% |
| update/api/reuse/1 | 1,364.4536 | 9.4% |
| erase/api/reuse/1 | 1,333.7919 | 4.4% |
| update/api/reuse/100 | 6,843.488 | 6.4% |
| erase/api/reuse/100 | 8,494.29833 | 16.7% |
| application/native/1 | 179.39484 | 1.7% |
| application/api/1 | 186.78351 | 8.8% |
| application/native/1000 | 906.2885 | 3.1% |
| application/api/1000 | 1,042.23231 | 8.4% |
| application/native/100000 | 76,493.823 | 1.2% |
| application/api/100000 | 101,931.506 | 0.7% |
| query/typed | 536.73907 | 6.1% |
| query/dynamic | 509.07349 | 5.8% |
| query/scalar | 255.55219 | 9.9% |
| query/tuple | 509.30252 | 2.3% |
| query/named | 493.67656 | 2.3% |
| query/runtime | 511.36447 | 14.8% |
| query/inner | 622.38194 | 15.8% |
| query/left | 601.62959 | 6.5% |
| query/grouped | 9,396.19133 | 4.4% |
| query/in/1 | 67.73906 | 10.0% |
| query/in/16 | 95.44376 | 11.2% |
| query/in/256 | 316.76447 | 4.0% |
| stream/all | 38,075.202 | 5.9% |
| stream/first | 33,864.336 | 4.3% |
| schema/single | 2,752.07455 | 6.3% |
| schema/multiple | 10,588.9855 | 4.5% |
| construct/typed | 0.01298 | 7.7% |
| construct/dynamic | 0.07206 | 1.3% |
| construct/resolve | 0.00159 | 5.4% |
| construct/projection | 0.01824 | 1.0% |
| construct/owned | 0.0151 | 2.5% |
| construct/in/1 | 0.02826 | 5.1% |
| construct/in/16 | 0.03366 | 1.6% |
| construct/in/256 | 0.18746 | 2.7% |
| construct/copy | 0.03741 | 2.8% |
| construct/move_pair | 0.00863 | 3.0% |
