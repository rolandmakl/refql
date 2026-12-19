# PostgreSQL measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Server

Server 170012, libpq 170012. Google Benchmark v1.9.1, 2026-12-19T08:19:49+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 9212 |
| eager | 32316 |
| stream | 9436 |
| first | 9376 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 159.20819 | 12.1% |
| scan/native/once/1000 | 507.09258 | 13.0% |
| scan/native/once/100000 | 42,452.294 | 1.9% |
| wide/native/once | 1,592.42965 | 2.9% |
| miss/native/once | 76.87931 | 6.1% |
| hit/native/once | 78.26979 | 3.5% |
| insert/native/once/1 | 1,731.6398 | 22.1% |
| insert/native/once/100 | 9,223.42533 | 3.9% |
| insert/native/once/1000 | 75,920.023 | 2.8% |
| insert/native/once/10000 | 746,547.698 | 10.3% |
| autocommit/native/once/20 | 27,306.698 | 8.5% |
| generated/native/once/100 | 9,089.04333 | 1.8% |
| update/native/once/1 | 1,661.4832 | 2.2% |
| erase/native/once/1 | 1,390.15105 | 4.5% |
| update/native/once/100 | 9,549.09767 | 23.7% |
| erase/native/once/100 | 14,209.17833 | 11.1% |
| scan/driver/once/100 | 162.17364 | 1.6% |
| scan/driver/once/1000 | 634.2822 | 16.1% |
| scan/driver/once/100000 | 44,187.732 | 0.7% |
| wide/driver/once | 1,835.51707 | 8.6% |
| miss/driver/once | 113.5659 | 27.9% |
| hit/driver/once | 80.31777 | 2.1% |
| insert/driver/once/1 | 1,413.65325 | 0.1% |
| insert/driver/once/100 | 10,410.922 | 19.0% |
| insert/driver/once/1000 | 117,479.736 | 29.6% |
| insert/driver/once/10000 | 761,525.567 | 2.9% |
| autocommit/driver/once/20 | 29,908.778 | 2.5% |
| generated/driver/once/100 | 15,516.72467 | 13.4% |
| update/driver/once/1 | 1,461.0139 | 12.4% |
| erase/driver/once/1 | 1,592.2896 | 8.1% |
| update/driver/once/100 | 10,568.73833 | 4.5% |
| erase/driver/once/100 | 9,670.91967 | 10.4% |
| scan/mapping/once/100 | 142.01413 | 3.9% |
| scan/mapping/once/1000 | 587.73944 | 2.6% |
| scan/mapping/once/100000 | 52,232.048 | 1.3% |
| wide/mapping/once | 1,965.931 | 1.7% |
| miss/mapping/once | 74.59638 | 1.3% |
| hit/mapping/once | 79.33744 | 9.8% |
| insert/mapping/once/1 | 1,364.89385 | 11.1% |
| insert/mapping/once/100 | 9,353.686 | 7.4% |
| insert/mapping/once/1000 | 73,729.077 | 0.5% |
| insert/mapping/once/10000 | 732,958.677 | 7.3% |
| autocommit/mapping/once/20 | 25,069.156 | 4.2% |
| scan/native/reuse/100 | 87.20679 | 5.1% |
| scan/native/reuse/1000 | 413.63364 | 1.0% |
| scan/native/reuse/100000 | 40,304.246 | 1.1% |
| wide/native/reuse | 1,621.93969 | 11.8% |
| miss/native/reuse | 86.7774 | 4.0% |
| hit/native/reuse | 76.66148 | 26.8% |
| insert/native/reuse/1 | 1,448.91605 | 5.4% |
| insert/native/reuse/100 | 6,404.564 | 4.3% |
| insert/native/reuse/1000 | 52,817.302 | 3.6% |
| insert/native/reuse/10000 | 549,774.414 | 7.3% |
| autocommit/native/reuse/20 | 22,814.659 | 3.4% |
| generated/native/reuse/100 | 6,588.21267 | 1.4% |
| update/native/reuse/1 | 1,375.54965 | 16.3% |
| erase/native/reuse/1 | 1,456.09255 | 6.4% |
| update/native/reuse/100 | 10,666.58033 | 9.4% |
| erase/native/reuse/100 | 7,407.08533 | 14.4% |
| scan/driver/reuse/100 | 109.13152 | 5.3% |
| scan/driver/reuse/1000 | 467.4944 | 0.4% |
| scan/driver/reuse/100000 | 48,480.388 | 3.2% |
| wide/driver/reuse | 1,710.20631 | 2.3% |
| miss/driver/reuse | 47.09948 | 2.8% |
| hit/driver/reuse | 51.68311 | 7.1% |
| insert/driver/reuse/1 | 1,359.9595 | 6.4% |
| insert/driver/reuse/100 | 6,815.021 | 4.4% |
| insert/driver/reuse/1000 | 54,082.579 | 4.8% |
| insert/driver/reuse/10000 | 689,119.401 | 15.6% |
| autocommit/driver/reuse/20 | 30,898.339 | 13.8% |
| generated/driver/reuse/100 | 8,970.191 | 16.1% |
| update/driver/reuse/1 | 1,790.1252 | 14.7% |
| erase/driver/reuse/1 | 1,382.184 | 20.9% |
| update/driver/reuse/100 | 7,042.697 | 3.1% |
| erase/driver/reuse/100 | 6,304.21233 | 1.5% |
| scan/mapping/reuse/100 | 129.69637 | 4.6% |
| scan/mapping/reuse/1000 | 569.06802 | 0.8% |
| scan/mapping/reuse/100000 | 51,091.787 | 0.7% |
| wide/mapping/reuse | 1,930.72279 | 14.3% |
| miss/mapping/reuse | 85.19409 | 3.2% |
| hit/mapping/reuse | 86.64892 | 9.4% |
| insert/mapping/reuse/1 | 1,379.22025 | 4.6% |
| insert/mapping/reuse/100 | 7,105.46433 | 3.3% |
| insert/mapping/reuse/1000 | 56,530.023 | 1.4% |
| insert/mapping/reuse/10000 | 537,080.886 | 4.3% |
| autocommit/mapping/reuse/20 | 23,503.537 | 9.8% |
| scan/api/once/100 | 164.44341 | 3.2% |
| scan/api/once/1000 | 673.26509 | 11.5% |
| scan/api/once/100000 | 63,911.381 | 3.0% |
| miss/api/once | 78.70603 | 7.1% |
| hit/api/once | 80.96177 | 4.5% |
| insert/api/once/1 | 1,354.75615 | 0.7% |
| insert/api/once/100 | 9,135.39933 | 9.2% |
| insert/api/once/1000 | 80,120.495 | 5.6% |
| insert/api/once/10000 | 746,154.366 | 11.1% |
| autocommit/api/once/20 | 24,065.303 | 1.7% |
| generated/api/once/100 | 9,533.512 | 2.0% |
| update/api/once/1 | 1,388.7702 | 3.0% |
| erase/api/once/1 | 1,371.8214 | 1.9% |
| update/api/once/100 | 13,128.35033 | 24.0% |
| erase/api/once/100 | 14,558.98333 | 4.3% |
| query/typed | 633.71722 | 5.0% |
| query/dynamic | 612.66913 | 1.1% |
| query/scalar | 295.04673 | 1.7% |
| query/tuple | 547.8224 | 1.1% |
| query/named | 604.49155 | 3.4% |
| query/runtime | 553.64054 | 0.7% |
| query/inner | 652.77802 | 0.6% |
| query/left | 695.44509 | 5.0% |
| query/grouped | 10,127.175 | 2.5% |
| query/in/1 | 83.78802 | 3.5% |
| query/in/16 | 109.6438 | 5.8% |
| query/in/256 | 362.24071 | 1.0% |
| stream/all | 43,958.001 | 1.9% |
| stream/first | 36,941.606 | 1.2% |
| schema/single | 2,911.68743 | 4.7% |
| schema/multiple | 14,186.809 | 3.6% |
| construct/typed | 0.01481 | 18.1% |
| construct/dynamic | 0.07485 | 1.6% |
| construct/resolve | 0.00158 | 0.1% |
| construct/projection | 0.01834 | 0.4% |
| construct/owned | 0.01499 | 0.7% |
| construct/in/1 | 0.02949 | 1.2% |
| construct/in/16 | 0.03499 | 0.8% |
| construct/in/256 | 0.19678 | 2.7% |
| construct/copy | 0.03881 | 0.7% |
| construct/move_pair | 0.00915 | 1.4% |

## Consumer compilation

Each time includes linking. Peak memory is the clean build's maximum RSS. Sizes are bytes.

| Case | Fields | Clean s | Rebuild s | Peak KiB | Object B | Executable B |
| --- | --- | --- | --- | --- | --- | --- |
| driver | 0 | 1.37 | 1.22 | 227720 | 6256 | 108744 |
| metadata | 5 | 1.51 | 1.46 | 272792 | 8072 | 134456 |
| metadata | 20 | 1.66 | 1.45 | 277532 | 9632 | 134456 |
| metadata | 100 | 2.05 | 1.99 | 336200 | 17952 | 142648 |
| mapping | 5 | 3.69 | 3.45 | 352200 | 137712 | 217488 |
| mapping | 20 | 3.21 | 3.18 | 343160 | 129328 | 205768 |
| mapping | 100 | 3.53 | 3.79 | 357932 | 149792 | 207712 |
| crud | 5 | 3.86 | 3.54 | 357524 | 156960 | 283792 |
| crud | 20 | 3.3 | 3.2 | 349468 | 148616 | 264424 |
| crud | 100 | 6.23 | 6.1 | 415908 | 320696 | 363792 |
| typed | 5 | 3.63 | 3.64 | 388824 | 119832 | 314760 |
| typed | 20 | 3.26 | 3.44 | 380152 | 117416 | 310920 |
| typed | 100 | 3.6 | 3.62 | 381696 | 139768 | 320760 |
| dynamic | 5 | 4.31 | 4.1 | 409224 | 164648 | 342736 |
| dynamic | 20 | 4.58 | 4.62 | 427456 | 276888 | 396040 |
| dynamic | 100 | 10.31 | 10.5 | 837848 | 879872 | 648856 |
| grouped | 5 | 2.47 | 2.44 | 368716 | 61152 | 259600 |
| grouped | 20 | 2.74 | 2.56 | 369116 | 62656 | 263696 |
| grouped | 100 | 3.14 | 2.85 | 372692 | 70656 | 267792 |
