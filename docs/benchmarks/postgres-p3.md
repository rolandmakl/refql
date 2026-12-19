# PostgreSQL measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Server

Server 170012, libpq 170012. Google Benchmark v1.9.1, 2026-12-19T18:58:56+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 9144 |
| eager | 31360 |
| stream | 9156 |
| first | 9208 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 122.20353 | 2.7% |
| scan/native/once/1000 | 448.16841 | 2.6% |
| scan/native/once/100000 | 40,773.407 | 5.5% |
| wide/native/once | 1,571.77135 | 4.9% |
| miss/native/once | 80.13228 | 5.9% |
| hit/native/once | 78.88252 | 4.1% |
| insert/native/once/1 | 1,439.808 | 2.0% |
| insert/native/once/100 | 10,135.456 | 14.9% |
| insert/native/once/1000 | 74,719.046 | 5.2% |
| insert/native/once/10000 | 958,333.624 | 8.6% |
| autocommit/native/once/20 | 26,051.715 | 19.9% |
| generated/native/once/100 | 10,611.10633 | 3.7% |
| update/native/once/1 | 1,530.33115 | 5.2% |
| erase/native/once/1 | 1,385.2494 | 1.0% |
| update/native/once/100 | 10,044.889 | 4.3% |
| erase/native/once/100 | 9,026.272 | 2.0% |
| scan/driver/once/100 | 126.76423 | 2.4% |
| scan/driver/once/1000 | 478.57936 | 0.5% |
| scan/driver/once/100000 | 42,308.863 | 1.0% |
| wide/driver/once | 1,675.02144 | 2.9% |
| miss/driver/once | 133.40622 | 14.7% |
| hit/driver/once | 92.28989 | 27.5% |
| insert/driver/once/1 | 1,377.89235 | 11.0% |
| insert/driver/once/100 | 9,106.396 | 4.4% |
| insert/driver/once/1000 | 80,993.717 | 2.4% |
| insert/driver/once/10000 | 777,534.263 | 9.8% |
| autocommit/driver/once/20 | 26,290.333 | 5.9% |
| generated/driver/once/100 | 9,855.127 | 5.1% |
| update/driver/once/1 | 1,427.577 | 15.1% |
| erase/driver/once/1 | 1,730.0925 | 16.7% |
| update/driver/once/100 | 11,047.94033 | 21.3% |
| erase/driver/once/100 | 9,559.39567 | 1.7% |
| scan/mapping/once/100 | 137.23891 | 3.7% |
| scan/mapping/once/1000 | 511.4026 | 1.2% |
| scan/mapping/once/100000 | 45,383.425 | 2.0% |
| wide/mapping/once | 1,759.50694 | 1.6% |
| miss/mapping/once | 81.15349 | 5.3% |
| hit/mapping/once | 78.6518 | 4.1% |
| insert/mapping/once/1 | 1,461.51205 | 0.6% |
| insert/mapping/once/100 | 8,822.94833 | 11.0% |
| insert/mapping/once/1000 | 73,939.055 | 4.8% |
| insert/mapping/once/10000 | 830,199.619 | 15.7% |
| autocommit/mapping/once/20 | 32,435.092 | 5.5% |
| scan/native/reuse/100 | 123.67642 | 9.5% |
| scan/native/reuse/1000 | 440.01036 | 8.4% |
| scan/native/reuse/100000 | 42,049.798 | 8.2% |
| wide/native/reuse | 1,594.93006 | 5.5% |
| miss/native/reuse | 71.50722 | 5.7% |
| hit/native/reuse | 53.95061 | 1.8% |
| insert/native/reuse/1 | 1,449.34955 | 5.4% |
| insert/native/reuse/100 | 6,598.34267 | 6.6% |
| insert/native/reuse/1000 | 52,510.518 | 32.2% |
| insert/native/reuse/10000 | 521,764.741 | 12.0% |
| autocommit/native/reuse/20 | 24,243.338 | 4.5% |
| generated/native/reuse/100 | 6,480.774 | 8.1% |
| update/native/reuse/1 | 1,385.9754 | 1.9% |
| erase/native/reuse/1 | 1,419.09115 | 13.4% |
| update/native/reuse/100 | 6,985.75933 | 6.3% |
| erase/native/reuse/100 | 6,141.317 | 3.8% |
| scan/driver/reuse/100 | 122.94837 | 9.8% |
| scan/driver/reuse/1000 | 532.65233 | 12.8% |
| scan/driver/reuse/100000 | 42,627.107 | 1.3% |
| wide/driver/reuse | 1,659.61265 | 1.8% |
| miss/driver/reuse | 87.89112 | 20.3% |
| hit/driver/reuse | 75.58871 | 25.3% |
| insert/driver/reuse/1 | 1,882.2207 | 8.2% |
| insert/driver/reuse/100 | 8,152.11567 | 25.9% |
| insert/driver/reuse/1000 | 66,128.512 | 5.7% |
| insert/driver/reuse/10000 | 551,171.711 | 5.6% |
| autocommit/driver/reuse/20 | 24,538.439 | 5.4% |
| generated/driver/reuse/100 | 6,893.01633 | 3.4% |
| update/driver/reuse/1 | 1,418.04035 | 13.8% |
| erase/driver/reuse/1 | 1,466.59545 | 13.0% |
| update/driver/reuse/100 | 6,869.83867 | 1.9% |
| erase/driver/reuse/100 | 7,350.159 | 24.9% |
| scan/mapping/reuse/100 | 124.83792 | 7.8% |
| scan/mapping/reuse/1000 | 494.76956 | 1.1% |
| scan/mapping/reuse/100000 | 46,852.566 | 0.8% |
| wide/mapping/reuse | 1,866.93288 | 28.6% |
| miss/mapping/reuse | 55.69196 | 9.8% |
| hit/mapping/reuse | 49.48767 | 4.5% |
| insert/mapping/reuse/1 | 1,504.7344 | 9.1% |
| insert/mapping/reuse/100 | 6,710.07833 | 6.5% |
| insert/mapping/reuse/1000 | 54,269.127 | 2.7% |
| insert/mapping/reuse/10000 | 642,626.253 | 5.1% |
| autocommit/mapping/reuse/20 | 25,420.251 | 6.5% |
| scan/api/once/100 | 149.03804 | 2.1% |
| scan/api/once/1000 | 487.39231 | 1.5% |
| scan/api/once/100000 | 42,411.149 | 1.5% |
| miss/api/once | 74.58433 | 4.6% |
| hit/api/once | 82.64289 | 6.9% |
| insert/api/once/1 | 1,383.6901 | 1.5% |
| insert/api/once/100 | 9,180.883 | 3.6% |
| insert/api/once/1000 | 72,779.628 | 7.4% |
| insert/api/once/10000 | 840,635.423 | 9.6% |
| autocommit/api/once/20 | 26,700.871 | 2.6% |
| generated/api/once/100 | 9,565.962 | 4.2% |
| update/api/once/1 | 1,594.53065 | 18.7% |
| erase/api/once/1 | 1,569.60155 | 6.9% |
| update/api/once/100 | 9,808.26833 | 12.7% |
| erase/api/once/100 | 9,326.62567 | 7.1% |
| miss/api/reuse | 50.07687 | 4.1% |
| hit/api/reuse | 48.13957 | 1.6% |
| insert/api/reuse/1 | 1,374.573 | 3.5% |
| insert/api/reuse/100 | 7,375.055 | 7.0% |
| insert/api/reuse/1000 | 98,675.273 | 23.9% |
| insert/api/reuse/10000 | 530,760.441 | 2.6% |
| autocommit/api/reuse/20 | 24,168.38 | 2.9% |
| generated/api/reuse/100 | 8,478.22033 | 24.1% |
| update/api/reuse/1 | 1,790.0747 | 16.0% |
| erase/api/reuse/1 | 1,420.6176 | 4.9% |
| update/api/reuse/100 | 7,296.11333 | 11.4% |
| erase/api/reuse/100 | 6,302.52933 | 3.9% |
| application/native/1 | 255.02579 | 41.4% |
| application/api/1 | 282.01792 | 40.5% |
| application/native/1000 | 1,025.94537 | 1.2% |
| application/api/1000 | 1,129.50789 | 6.1% |
| application/native/100000 | 87,303.951 | 5.1% |
| application/api/100000 | 94,993.644 | 6.0% |
| query/typed | 476.87568 | 3.2% |
| query/dynamic | 496.2447 | 2.3% |
| query/scalar | 252.70479 | 1.2% |
| query/tuple | 452.41871 | 0.2% |
| query/named | 450.83312 | 1.1% |
| query/runtime | 475.44458 | 8.0% |
| query/inner | 544.94376 | 2.5% |
| query/left | 580.26963 | 2.0% |
| query/grouped | 12,180.04933 | 12.7% |
| query/in/1 | 137.72135 | 13.8% |
| query/in/16 | 118.18609 | 6.4% |
| query/in/256 | 332.79436 | 2.3% |
| stream/all | 26,616.609 | 10.2% |
| stream/first | 30,755.232 | 0.9% |
| schema/single | 2,806.3053 | 0.9% |
| schema/multiple | 11,749.023 | 2.4% |
| construct/typed | 0.01413 | 2.4% |
| construct/dynamic | 0.07397 | 2.7% |
| construct/resolve | 0.00171 | 3.5% |
| construct/projection | 0.01899 | 2.4% |
| construct/owned | 0.01603 | 3.8% |
| construct/in/1 | 0.02961 | 1.6% |
| construct/in/16 | 0.03491 | 3.7% |
| construct/in/256 | 0.2034 | 3.1% |
| construct/copy | 0.03954 | 0.6% |
| construct/move_pair | 0.00924 | 6.1% |
