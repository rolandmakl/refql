# SQLite measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Memory

SQLite 3.46.1, journal mode memory, synchronous 2. Google Benchmark v1.9.1, 2026-12-19T10:55:19+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 21508 |
| eager | 24172 |
| stream | 21556 |
| first | 21508 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 23.81142 | 3.4% |
| scan/native/once/1000 | 186.32291 | 0.6% |
| scan/native/once/100000 | 21,446.366 | 5.6% |
| wide/native/once | 678.72166 | 2.5% |
| miss/native/once | 2.10108 | 22.1% |
| hit/native/once | 2.41177 | 1.2% |
| insert/native/once/1 | 5.3332 | 23.5% |
| insert/native/once/100 | 382.11567 | 1.8% |
| insert/native/once/1000 | 3,816.985 | 2.1% |
| insert/native/once/10000 | 40,243.741 | 1.5% |
| autocommit/native/once/20 | 78.811 | 21.4% |
| generated/native/once/100 | 320.43333 | 7.7% |
| update/native/once/1 | 3.5415 | 10.4% |
| erase/native/once/1 | 3.38305 | 4.2% |
| update/native/once/100 | 172.018 | 3.0% |
| erase/native/once/100 | 134.45667 | 17.5% |
| scan/driver/once/100 | 31.38972 | 3.6% |
| scan/driver/once/1000 | 269.93066 | 16.6% |
| scan/driver/once/100000 | 27,815.98 | 2.0% |
| wide/driver/once | 924.81094 | 7.1% |
| miss/driver/once | 2.13745 | 1.5% |
| hit/driver/once | 2.60935 | 0.5% |
| insert/driver/once/1 | 12.61355 | 33.9% |
| insert/driver/once/100 | 378.56567 | 9.4% |
| insert/driver/once/1000 | 4,034.815 | 12.9% |
| insert/driver/once/10000 | 39,841.841 | 3.9% |
| autocommit/driver/once/20 | 76.359 | 26.6% |
| generated/driver/once/100 | 305.67367 | 2.6% |
| update/driver/once/1 | 3.18325 | 8.7% |
| erase/driver/once/1 | 3.3757 | 6.9% |
| update/driver/once/100 | 170.344 | 0.2% |
| erase/driver/once/100 | 133.63033 | 8.1% |
| scan/mapping/once/100 | 37.74614 | 2.8% |
| scan/mapping/once/1000 | 327.48029 | 2.9% |
| scan/mapping/once/100000 | 35,875.592 | 1.2% |
| wide/mapping/once | 1,155.12135 | 3.1% |
| miss/mapping/once | 2.17748 | 3.9% |
| hit/mapping/once | 2.58117 | 3.2% |
| insert/mapping/once/1 | 5.4606 | 25.4% |
| insert/mapping/once/100 | 379.107 | 14.7% |
| insert/mapping/once/1000 | 4,053.77 | 2.8% |
| insert/mapping/once/10000 | 43,073.131 | 3.2% |
| autocommit/mapping/once/20 | 77.225 | 20.5% |
| scan/native/reuse/100 | 18.60429 | 3.0% |
| scan/native/reuse/1000 | 175.9211 | 2.1% |
| scan/native/reuse/100000 | 20,563.455 | 3.1% |
| wide/native/reuse | 672.17521 | 1.5% |
| miss/native/reuse | 0.33559 | 1.6% |
| hit/native/reuse | 0.60651 | 4.6% |
| insert/native/reuse/1 | 3.17775 | 38.9% |
| insert/native/reuse/100 | 188.32 | 7.3% |
| insert/native/reuse/1000 | 2,004.843 | 5.5% |
| insert/native/reuse/10000 | 20,063.283 | 4.3% |
| autocommit/native/reuse/20 | 50.24 | 14.5% |
| generated/native/reuse/100 | 156.66233 | 17.6% |
| update/native/reuse/1 | 1.95655 | 4.5% |
| erase/native/reuse/1 | 2.0908 | 3.1% |
| update/native/reuse/100 | 48.00233 | 4.0% |
| erase/native/reuse/100 | 33.168 | 7.8% |
| scan/driver/reuse/100 | 26.01562 | 11.2% |
| scan/driver/reuse/1000 | 253.64345 | 1.4% |
| scan/driver/reuse/100000 | 27,066.442 | 2.8% |
| wide/driver/reuse | 875.61573 | 14.9% |
| miss/driver/reuse | 0.41032 | 17.7% |
| hit/driver/reuse | 0.70811 | 18.4% |
| insert/driver/reuse/1 | 3.7411 | 21.1% |
| insert/driver/reuse/100 | 220.32467 | 3.7% |
| insert/driver/reuse/1000 | 2,152.84 | 0.4% |
| insert/driver/reuse/10000 | 22,375.798 | 1.3% |
| autocommit/driver/reuse/20 | 41.311 | 17.5% |
| generated/driver/reuse/100 | 154.393 | 11.0% |
| update/driver/reuse/1 | 1.9411 | 11.6% |
| erase/driver/reuse/1 | 2.1224 | 110.2% |
| update/driver/reuse/100 | 50.97533 | 4.7% |
| erase/driver/reuse/100 | 51.81633 | 40.8% |
| scan/mapping/reuse/100 | 35.00301 | 3.4% |
| scan/mapping/reuse/1000 | 410.26267 | 17.7% |
| scan/mapping/reuse/100000 | 41,680.928 | 9.8% |
| wide/mapping/reuse | 1,226.92033 | 9.6% |
| miss/mapping/reuse | 0.37002 | 3.1% |
| hit/mapping/reuse | 0.79231 | 2.4% |
| insert/mapping/reuse/1 | 3.5794 | 21.1% |
| insert/mapping/reuse/100 | 206.528 | 3.1% |
| insert/mapping/reuse/1000 | 2,255.427 | 10.9% |
| insert/mapping/reuse/10000 | 22,636.247 | 1.0% |
| autocommit/mapping/reuse/20 | 45.099 | 14.4% |
| scan/api/once/100 | 35.15405 | 22.9% |
| scan/api/once/1000 | 307.80225 | 12.0% |
| scan/api/once/100000 | 29,902.613 | 4.5% |
| miss/api/once | 2.84742 | 4.3% |
| hit/api/once | 3.51803 | 6.1% |
| insert/api/once/1 | 5.82455 | 22.9% |
| insert/api/once/100 | 431.85133 | 4.8% |
| insert/api/once/1000 | 4,507.727 | 11.7% |
| insert/api/once/10000 | 46,260.398 | 4.0% |
| autocommit/api/once/20 | 84.223 | 35.7% |
| generated/api/once/100 | 359.24667 | 3.0% |
| update/api/once/1 | 3.4958 | 17.3% |
| erase/api/once/1 | 3.5215 | 3.4% |
| update/api/once/100 | 212.05633 | 46.7% |
| erase/api/once/100 | 168.64667 | 43.3% |
| miss/api/reuse | 0.37555 | 14.3% |
| hit/api/reuse | 0.81165 | 1.5% |
| insert/api/reuse/1 | 3.46975 | 113.6% |
| insert/api/reuse/100 | 220.829 | 5.2% |
| insert/api/reuse/1000 | 2,104.697 | 3.7% |
| insert/api/reuse/10000 | 22,480.702 | 3.9% |
| autocommit/api/reuse/20 | 44.04 | 15.3% |
| generated/api/reuse/100 | 165.444 | 3.0% |
| update/api/reuse/1 | 2.3448 | 12.4% |
| erase/api/reuse/1 | 2.22075 | 3.0% |
| update/api/reuse/100 | 56.63567 | 5.8% |
| erase/api/reuse/100 | 40.852 | 5.4% |
| application/native/1 | 7.73594 | 3.6% |
| application/api/1 | 9.32798 | 2.3% |
| application/native/1000 | 552.57662 | 1.5% |
| application/api/1000 | 621.39109 | 3.0% |
| application/native/100000 | 58,125.28 | 0.2% |
| application/api/100000 | 66,581.377 | 1.4% |
| query/typed | 264.05307 | 3.3% |
| query/dynamic | 278.92869 | 6.4% |
| query/scalar | 91.51853 | 4.0% |
| query/tuple | 224.54799 | 3.0% |
| query/named | 233.79627 | 4.5% |
| query/runtime | 293.46319 | 5.1% |
| query/inner | 213.58369 | 5.2% |
| query/left | 253.80225 | 1.7% |
| query/grouped | 22,267.267 | 2.5% |
| query/in/1 | 3.47421 | 1.1% |
| query/in/16 | 13.83096 | 2.1% |
| query/in/256 | 178.78533 | 3.6% |
| stream/all | 23,732.457 | 2.9% |
| stream/first | 3.78388 | 12.0% |
| schema/single | 44.6019 | 2.9% |
| schema/multiple | 168.79386 | 6.4% |
| construct/typed | 0.01341 | 4.6% |
| construct/dynamic | 0.07252 | 6.7% |
| construct/resolve | 0.00172 | 16.6% |
| construct/projection | 0.01816 | 2.4% |
| construct/owned | 0.0154 | 47.9% |
| construct/in/1 | 0.02948 | 1.2% |
| construct/in/16 | 0.04374 | 19.4% |
| construct/in/256 | 0.20728 | 14.6% |
| construct/copy | 0.04102 | 3.3% |
| construct/move_pair | 0.00999 | 4.1% |

## File

SQLite 3.46.1, journal mode delete, synchronous 2. Google Benchmark v1.9.1, 2026-12-19T10:55:29+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 8240 |
| eager | 18712 |
| stream | 8324 |
| first | 8212 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 28.7498 | 5.0% |
| scan/native/once/1000 | 198.377 | 2.4% |
| scan/native/once/100000 | 23,389.464 | 3.4% |
| wide/native/once | 691.65149 | 1.1% |
| miss/native/once | 3.89349 | 1.1% |
| hit/native/once | 4.07508 | 1.4% |
| insert/native/once/1 | 5,557.27085 | 7.3% |
| insert/native/once/100 | 5,423.66767 | 3.7% |
| insert/native/once/1000 | 9,597.748 | 5.7% |
| insert/native/once/10000 | 47,960.621 | 5.5% |
| autocommit/native/once/20 | 99,702.851 | 14.1% |
| generated/native/once/100 | 5,333.25433 | 4.3% |
| update/native/once/1 | 4,959.80705 | 2.8% |
| erase/native/once/1 | 5,099.13855 | 16.9% |
| update/native/once/100 | 5,028.82667 | 2.7% |
| erase/native/once/100 | 5,107.49067 | 2.4% |
| scan/driver/once/100 | 33.97135 | 7.7% |
| scan/driver/once/1000 | 265.88603 | 0.5% |
| scan/driver/once/100000 | 30,847.897 | 5.4% |
| wide/driver/once | 897.97813 | 3.8% |
| miss/driver/once | 3.98597 | 3.2% |
| hit/driver/once | 4.83023 | 5.7% |
| insert/driver/once/1 | 4,923.70625 | 12.0% |
| insert/driver/once/100 | 5,477.916 | 10.2% |
| insert/driver/once/1000 | 8,744.81 | 8.3% |
| insert/driver/once/10000 | 44,876.633 | 2.0% |
| autocommit/driver/once/20 | 93,939.444 | 2.7% |
| generated/driver/once/100 | 5,382.832 | 2.2% |
| update/driver/once/1 | 4,917.84925 | 3.2% |
| erase/driver/once/1 | 5,310.3677 | 3.7% |
| update/driver/once/100 | 6,543.93967 | 13.0% |
| erase/driver/once/100 | 4,663.423 | 5.7% |
| scan/mapping/once/100 | 39.04063 | 1.3% |
| scan/mapping/once/1000 | 330.10771 | 3.6% |
| scan/mapping/once/100000 | 37,060.837 | 0.9% |
| wide/mapping/once | 1,152.15636 | 3.0% |
| miss/mapping/once | 4.76955 | 12.7% |
| hit/mapping/once | 4.83427 | 2.0% |
| insert/mapping/once/1 | 5,368.2572 | 19.4% |
| insert/mapping/once/100 | 5,115.365 | 21.0% |
| insert/mapping/once/1000 | 8,921.88 | 2.2% |
| insert/mapping/once/10000 | 46,513.107 | 12.3% |
| autocommit/mapping/once/20 | 103,394.641 | 5.3% |
| scan/native/reuse/100 | 22.49194 | 3.5% |
| scan/native/reuse/1000 | 188.78864 | 6.2% |
| scan/native/reuse/100000 | 22,817.565 | 3.0% |
| wide/native/reuse | 672.1152 | 3.6% |
| miss/native/reuse | 1.98182 | 5.0% |
| hit/native/reuse | 2.21108 | 1.5% |
| insert/native/reuse/1 | 4,799.556 | 2.0% |
| insert/native/reuse/100 | 5,162.771 | 6.1% |
| insert/native/reuse/1000 | 6,908.555 | 4.7% |
| insert/native/reuse/10000 | 23,957.592 | 2.6% |
| autocommit/native/reuse/20 | 92,449.478 | 2.5% |
| generated/native/reuse/100 | 5,179.305 | 6.0% |
| update/native/reuse/1 | 5,271.34715 | 5.3% |
| erase/native/reuse/1 | 5,528.3465 | 11.4% |
| update/native/reuse/100 | 4,843.71567 | 1.6% |
| erase/native/reuse/100 | 9,311.85233 | 51.2% |
| scan/driver/reuse/100 | 30.81749 | 2.7% |
| scan/driver/reuse/1000 | 290.63049 | 4.9% |
| scan/driver/reuse/100000 | 31,011.973 | 4.7% |
| wide/driver/reuse | 997.08183 | 21.5% |
| miss/driver/reuse | 2.38995 | 17.6% |
| hit/driver/reuse | 2.46257 | 3.9% |
| insert/driver/reuse/1 | 5,230.3289 | 6.2% |
| insert/driver/reuse/100 | 5,042.61933 | 7.8% |
| insert/driver/reuse/1000 | 6,867.343 | 11.5% |
| insert/driver/reuse/10000 | 26,766.221 | 13.2% |
| autocommit/driver/reuse/20 | 105,756.181 | 1.4% |
| generated/driver/reuse/100 | 5,745.05467 | 5.3% |
| update/driver/reuse/1 | 5,142.44 | 4.6% |
| erase/driver/reuse/1 | 5,331.9047 | 8.6% |
| update/driver/reuse/100 | 4,865.87967 | 33.8% |
| erase/driver/reuse/100 | 5,164.49067 | 20.8% |
| scan/mapping/reuse/100 | 36.4319 | 18.4% |
| scan/mapping/reuse/1000 | 333.98596 | 1.7% |
| scan/mapping/reuse/100000 | 37,066.43 | 2.1% |
| wide/mapping/reuse | 1,087.69942 | 1.8% |
| miss/mapping/reuse | 1.91969 | 3.6% |
| hit/mapping/reuse | 3.42211 | 12.9% |
| insert/mapping/reuse/1 | 5,843.35695 | 6.4% |
| insert/mapping/reuse/100 | 4,857.28567 | 2.2% |
| insert/mapping/reuse/1000 | 7,053.75 | 3.8% |
| insert/mapping/reuse/10000 | 25,600.626 | 1.8% |
| autocommit/mapping/reuse/20 | 111,555.908 | 6.7% |
| scan/api/once/100 | 35.89667 | 4.5% |
| scan/api/once/1000 | 298.87449 | 12.2% |
| scan/api/once/100000 | 31,900.611 | 3.3% |
| miss/api/once | 4.95606 | 8.5% |
| hit/api/once | 5.38887 | 8.1% |
| insert/api/once/1 | 5,436.2501 | 4.8% |
| insert/api/once/100 | 5,754.919 | 8.0% |
| insert/api/once/1000 | 11,139.38 | 10.1% |
| insert/api/once/10000 | 50,211.654 | 2.3% |
| autocommit/api/once/20 | 105,642.297 | 11.2% |
| generated/api/once/100 | 6,132.53133 | 9.4% |
| update/api/once/1 | 5,278.1147 | 9.1% |
| erase/api/once/1 | 6,329.5865 | 7.9% |
| update/api/once/100 | 4,855.15433 | 2.1% |
| erase/api/once/100 | 5,549.85067 | 14.7% |
| miss/api/reuse | 2.45297 | 16.1% |
| hit/api/reuse | 2.64704 | 2.4% |
| insert/api/reuse/1 | 5,554.2848 | 6.0% |
| insert/api/reuse/100 | 5,222.41933 | 8.3% |
| insert/api/reuse/1000 | 7,041.556 | 39.6% |
| insert/api/reuse/10000 | 26,230.998 | 4.6% |
| autocommit/api/reuse/20 | 101,635.877 | 6.1% |
| generated/api/reuse/100 | 5,464.53067 | 2.7% |
| update/api/reuse/1 | 5,344.77585 | 8.4% |
| erase/api/reuse/1 | 4,827.9772 | 5.8% |
| update/api/reuse/100 | 5,661.28667 | 6.3% |
| erase/api/reuse/100 | 4,716.20367 | 25.6% |
| application/native/1 | 11.65708 | 18.3% |
| application/api/1 | 15.00275 | 12.0% |
| application/native/1000 | 593.28374 | 4.1% |
| application/api/1000 | 673.99991 | 3.5% |
| application/native/100000 | 75,603.891 | 12.8% |
| application/api/100000 | 77,519.546 | 6.1% |
| query/typed | 326.35207 | 11.7% |
| query/dynamic | 276.08808 | 2.9% |
| query/scalar | 94.41303 | 0.6% |
| query/tuple | 221.98696 | 3.0% |
| query/named | 223.5471 | 3.6% |
| query/runtime | 266.04211 | 4.1% |
| query/inner | 222.13043 | 1.5% |
| query/left | 262.86235 | 25.3% |
| query/grouped | 23,550.87 | 1.1% |
| query/in/1 | 5.51152 | 2.3% |
| query/in/16 | 16.22304 | 1.3% |
| query/in/256 | 172.76583 | 3.5% |
| stream/all | 23,290.839 | 3.0% |
| stream/first | 5.38895 | 2.5% |
| schema/single | 56.9139 | 5.9% |
| schema/multiple | 214.2731 | 4.9% |
| construct/typed | 0.01301 | 0.4% |
| construct/dynamic | 0.06735 | 1.1% |
| construct/resolve | 0.00151 | 1.9% |
| construct/projection | 0.01688 | 2.5% |
| construct/owned | 0.01425 | 2.7% |
| construct/in/1 | 0.02663 | 3.5% |
| construct/in/16 | 0.03304 | 2.9% |
| construct/in/256 | 0.18172 | 1.4% |
| construct/copy | 0.0351 | 2.5% |
| construct/move_pair | 0.00898 | 3.5% |
