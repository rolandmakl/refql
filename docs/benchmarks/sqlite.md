# SQLite measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Memory

SQLite 3.46.1, journal mode memory, synchronous 2. Google Benchmark v1.9.1, 2026-12-19T08:18:56+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 21512 |
| eager | 24832 |
| stream | 21596 |
| first | 21636 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 23.95367 | 1.7% |
| scan/native/once/1000 | 197.23439 | 1.9% |
| scan/native/once/100000 | 22,938.978 | 1.6% |
| wide/native/once | 749.5818 | 2.2% |
| miss/native/once | 2.68223 | 7.9% |
| hit/native/once | 2.84746 | 3.5% |
| insert/native/once/1 | 6.3469 | 24.3% |
| insert/native/once/100 | 416.304 | 2.9% |
| insert/native/once/1000 | 4,244.35 | 7.8% |
| insert/native/once/10000 | 47,144.071 | 9.2% |
| autocommit/native/once/20 | 128.019 | 45.4% |
| generated/native/once/100 | 326.46833 | 13.5% |
| update/native/once/1 | 3.38505 | 14.8% |
| erase/native/once/1 | 3.67695 | 12.4% |
| update/native/once/100 | 179.70067 | 2.9% |
| erase/native/once/100 | 152.11933 | 4.6% |
| scan/driver/once/100 | 32.45603 | 3.9% |
| scan/driver/once/1000 | 277.19191 | 1.0% |
| scan/driver/once/100000 | 29,515.727 | 1.4% |
| wide/driver/once | 982.55593 | 1.1% |
| miss/driver/once | 2.41399 | 6.1% |
| hit/driver/once | 2.74326 | 2.0% |
| insert/driver/once/1 | 6.0953 | 23.1% |
| insert/driver/once/100 | 418.078 | 3.7% |
| insert/driver/once/1000 | 4,667.778 | 6.6% |
| insert/driver/once/10000 | 45,353.522 | 6.5% |
| autocommit/driver/once/20 | 85.873 | 29.1% |
| generated/driver/once/100 | 393.38733 | 17.9% |
| update/driver/once/1 | 3.89785 | 12.5% |
| erase/driver/once/1 | 3.84875 | 1.1% |
| update/driver/once/100 | 220.09133 | 14.9% |
| erase/driver/once/100 | 155.10333 | 0.6% |
| scan/mapping/once/100 | 42.34244 | 1.8% |
| scan/mapping/once/1000 | 372.37641 | 1.9% |
| scan/mapping/once/100000 | 39,389.823 | 16.1% |
| wide/mapping/once | 1,374.64942 | 0.5% |
| miss/mapping/once | 2.31678 | 1.3% |
| hit/mapping/once | 2.8854 | 1.6% |
| insert/mapping/once/1 | 6.3152 | 23.6% |
| insert/mapping/once/100 | 423.02433 | 3.1% |
| insert/mapping/once/1000 | 4,753.281 | 7.5% |
| insert/mapping/once/10000 | 48,121.949 | 9.7% |
| autocommit/mapping/once/20 | 189.948 | 18.6% |
| scan/native/reuse/100 | 21.45417 | 13.1% |
| scan/native/reuse/1000 | 200.24476 | 1.6% |
| scan/native/reuse/100000 | 23,287.328 | 7.6% |
| wide/native/reuse | 747.55766 | 3.8% |
| miss/native/reuse | 0.375 | 2.6% |
| hit/native/reuse | 0.69801 | 7.4% |
| insert/native/reuse/1 | 3.88675 | 20.3% |
| insert/native/reuse/100 | 217.70133 | 18.1% |
| insert/native/reuse/1000 | 2,623.575 | 7.3% |
| insert/native/reuse/10000 | 27,883.66 | 17.9% |
| autocommit/native/reuse/20 | 44.174 | 31.5% |
| generated/native/reuse/100 | 162.02533 | 2.4% |
| update/native/reuse/1 | 2.1785 | 9.3% |
| erase/native/reuse/1 | 2.4235 | 17.1% |
| update/native/reuse/100 | 100.36733 | 12.3% |
| erase/native/reuse/100 | 37.77867 | 61.5% |
| scan/driver/reuse/100 | 38.06599 | 22.6% |
| scan/driver/reuse/1000 | 399.30392 | 23.3% |
| scan/driver/reuse/100000 | 30,123.08 | 3.8% |
| wide/driver/reuse | 1,187.44124 | 5.9% |
| miss/driver/reuse | 0.3765 | 4.4% |
| hit/driver/reuse | 0.73062 | 3.5% |
| insert/driver/reuse/1 | 3.6544 | 32.2% |
| insert/driver/reuse/100 | 229.07133 | 5.4% |
| insert/driver/reuse/1000 | 2,236.141 | 2.3% |
| insert/driver/reuse/10000 | 23,103.817 | 0.6% |
| autocommit/driver/reuse/20 | 45.5 | 18.7% |
| generated/driver/reuse/100 | 166.39467 | 1.2% |
| update/driver/reuse/1 | 2.3644 | 7.3% |
| erase/driver/reuse/1 | 2.27275 | 3.4% |
| update/driver/reuse/100 | 54.04033 | 8.2% |
| erase/driver/reuse/100 | 37.75 | 1.9% |
| scan/mapping/reuse/100 | 38.70597 | 6.4% |
| scan/mapping/reuse/1000 | 364.0844 | 0.8% |
| scan/mapping/reuse/100000 | 39,783.685 | 1.3% |
| wide/mapping/reuse | 1,315.72529 | 0.7% |
| miss/mapping/reuse | 0.37146 | 1.3% |
| hit/mapping/reuse | 0.82805 | 4.2% |
| insert/mapping/reuse/1 | 3.6378 | 32.0% |
| insert/mapping/reuse/100 | 227.57267 | 6.2% |
| insert/mapping/reuse/1000 | 2,636.769 | 11.3% |
| insert/mapping/reuse/10000 | 23,201.064 | 1.1% |
| autocommit/mapping/reuse/20 | 45.426 | 23.5% |
| scan/api/once/100 | 42.63391 | 4.0% |
| scan/api/once/1000 | 377.88658 | 1.4% |
| scan/api/once/100000 | 39,957.259 | 1.9% |
| miss/api/once | 3.01829 | 1.7% |
| hit/api/once | 3.57868 | 1.9% |
| insert/api/once/1 | 6.17685 | 29.9% |
| insert/api/once/100 | 472.323 | 9.3% |
| insert/api/once/1000 | 4,879.397 | 3.5% |
| insert/api/once/10000 | 49,677.694 | 1.4% |
| autocommit/api/once/20 | 92.084 | 30.1% |
| generated/api/once/100 | 394.006 | 5.6% |
| update/api/once/1 | 4.0916 | 68.7% |
| erase/api/once/1 | 4.308 | 51.5% |
| update/api/once/100 | 233.016 | 2.4% |
| erase/api/once/100 | 178.36133 | 11.8% |
| query/typed | 441.98281 | 10.1% |
| query/dynamic | 507.82987 | 14.1% |
| query/scalar | 148.26111 | 14.1% |
| query/tuple | 324.3119 | 10.9% |
| query/named | 291.19211 | 3.6% |
| query/runtime | 291.33859 | 3.3% |
| query/inner | 234.34191 | 8.1% |
| query/left | 273.62798 | 6.9% |
| query/grouped | 23,760.317 | 2.6% |
| query/in/1 | 4.28333 | 5.3% |
| query/in/16 | 17.88099 | 9.2% |
| query/in/256 | 216.23685 | 0.6% |
| stream/all | 32,955.77 | 0.7% |
| stream/first | 3.91755 | 3.6% |
| schema/single | 70.45769 | 7.8% |
| schema/multiple | 197.91321 | 3.6% |
| construct/typed | 0.01394 | 3.2% |
| construct/dynamic | 0.07271 | 4.2% |
| construct/resolve | 0.00162 | 5.9% |
| construct/projection | 0.02107 | 6.0% |
| construct/owned | 0.01587 | 5.9% |
| construct/in/1 | 0.03012 | 1.9% |
| construct/in/16 | 0.03823 | 12.2% |
| construct/in/256 | 0.19753 | 2.9% |
| construct/copy | 0.03904 | 0.8% |
| construct/move_pair | 0.00915 | 1.0% |

## File

SQLite 3.46.1, journal mode delete, synchronous 2. Google Benchmark v1.9.1, 2026-12-19T08:19:05+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 8264 |
| eager | 18504 |
| stream | 8244 |
| first | 8276 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 28.98804 | 15.3% |
| scan/native/once/1000 | 203.96302 | 14.1% |
| scan/native/once/100000 | 24,648.359 | 3.6% |
| wide/native/once | 740.69895 | 1.0% |
| miss/native/once | 4.32119 | 2.3% |
| hit/native/once | 4.67606 | 0.6% |
| insert/native/once/1 | 11,315.82885 | 4.6% |
| insert/native/once/100 | 12,339.56367 | 8.3% |
| insert/native/once/1000 | 16,926.475 | 6.3% |
| insert/native/once/10000 | 64,408.899 | 9.8% |
| autocommit/native/once/20 | 231,585.126 | 4.3% |
| generated/native/once/100 | 10,514.34867 | 26.9% |
| update/native/once/1 | 6,009.58035 | 29.8% |
| erase/native/once/1 | 5,275.63125 | 10.2% |
| update/native/once/100 | 5,184.87467 | 16.6% |
| erase/native/once/100 | 5,156.27467 | 4.0% |
| scan/driver/once/100 | 34.89045 | 7.4% |
| scan/driver/once/1000 | 266.8724 | 0.9% |
| scan/driver/once/100000 | 33,178.256 | 4.1% |
| wide/driver/once | 972.3129 | 0.8% |
| miss/driver/once | 4.16737 | 5.1% |
| hit/driver/once | 4.9603 | 5.8% |
| insert/driver/once/1 | 5,184.4681 | 3.4% |
| insert/driver/once/100 | 5,582.75733 | 2.2% |
| insert/driver/once/1000 | 9,115.149 | 4.6% |
| insert/driver/once/10000 | 48,204.253 | 2.5% |
| autocommit/driver/once/20 | 118,657.896 | 25.4% |
| generated/driver/once/100 | 5,094.085 | 11.3% |
| update/driver/once/1 | 4,694.7148 | 14.4% |
| erase/driver/once/1 | 4,737.5651 | 5.9% |
| update/driver/once/100 | 4,989.72167 | 4.9% |
| erase/driver/once/100 | 4,987.48133 | 4.5% |
| scan/mapping/once/100 | 45.61917 | 2.2% |
| scan/mapping/once/1000 | 399.04933 | 10.6% |
| scan/mapping/once/100000 | 45,847.279 | 11.9% |
| wide/mapping/once | 1,323.79255 | 1.8% |
| miss/mapping/once | 4.38144 | 1.4% |
| hit/mapping/once | 5.01419 | 0.8% |
| insert/mapping/once/1 | 5,149.14745 | 8.5% |
| insert/mapping/once/100 | 5,292.73267 | 3.3% |
| insert/mapping/once/1000 | 9,009.498 | 6.6% |
| insert/mapping/once/10000 | 48,291.182 | 6.0% |
| autocommit/mapping/once/20 | 97,184.061 | 0.9% |
| scan/native/reuse/100 | 22.92805 | 2.2% |
| scan/native/reuse/1000 | 198.22802 | 1.8% |
| scan/native/reuse/100000 | 24,692.153 | 0.7% |
| wide/native/reuse | 728.63575 | 1.1% |
| miss/native/reuse | 2.08999 | 0.8% |
| hit/native/reuse | 2.41048 | 0.9% |
| insert/native/reuse/1 | 5,194.01535 | 10.4% |
| insert/native/reuse/100 | 4,930.74867 | 2.9% |
| insert/native/reuse/1000 | 6,697.641 | 7.7% |
| insert/native/reuse/10000 | 25,178.047 | 1.0% |
| autocommit/native/reuse/20 | 92,092.771 | 2.3% |
| generated/native/reuse/100 | 6,913.40233 | 19.0% |
| update/native/reuse/1 | 4,711.92615 | 4.8% |
| erase/native/reuse/1 | 5,072.9626 | 2.2% |
| update/native/reuse/100 | 4,914.104 | 37.7% |
| erase/native/reuse/100 | 4,687.75967 | 2.0% |
| scan/driver/reuse/100 | 29.28873 | 1.4% |
| scan/driver/reuse/1000 | 267.9425 | 5.4% |
| scan/driver/reuse/100000 | 32,782.75 | 1.9% |
| wide/driver/reuse | 975.29667 | 1.3% |
| miss/driver/reuse | 2.00917 | 1.4% |
| hit/driver/reuse | 2.469 | 3.2% |
| insert/driver/reuse/1 | 5,016.677 | 1.8% |
| insert/driver/reuse/100 | 5,169.907 | 0.8% |
| insert/driver/reuse/1000 | 6,999.698 | 2.6% |
| insert/driver/reuse/10000 | 26,102.325 | 5.0% |
| autocommit/driver/reuse/20 | 100,464.986 | 2.1% |
| generated/driver/reuse/100 | 5,927.314 | 19.8% |
| update/driver/reuse/1 | 5,059.9044 | 16.5% |
| erase/driver/reuse/1 | 6,370.9749 | 19.3% |
| update/driver/reuse/100 | 5,593.98633 | 15.3% |
| erase/driver/reuse/100 | 4,887.98767 | 4.7% |
| scan/mapping/reuse/100 | 40.20984 | 1.6% |
| scan/mapping/reuse/1000 | 396.77522 | 5.3% |
| scan/mapping/reuse/100000 | 50,560.244 | 4.8% |
| wide/mapping/reuse | 1,359.06248 | 2.3% |
| miss/mapping/reuse | 2.11574 | 7.8% |
| hit/mapping/reuse | 2.60522 | 9.1% |
| insert/mapping/reuse/1 | 5,511.4995 | 4.7% |
| insert/mapping/reuse/100 | 6,474.425 | 6.4% |
| insert/mapping/reuse/1000 | 8,663.403 | 5.9% |
| insert/mapping/reuse/10000 | 26,862.598 | 5.3% |
| autocommit/mapping/reuse/20 | 101,882.627 | 14.5% |
| scan/api/once/100 | 44.41593 | 0.8% |
| scan/api/once/1000 | 371.51733 | 1.4% |
| scan/api/once/100000 | 40,716.902 | 3.0% |
| miss/api/once | 4.90155 | 4.6% |
| hit/api/once | 5.55801 | 1.5% |
| insert/api/once/1 | 6,244.23685 | 4.5% |
| insert/api/once/100 | 7,526.437 | 8.7% |
| insert/api/once/1000 | 10,846.615 | 10.3% |
| insert/api/once/10000 | 58,463.387 | 7.2% |
| autocommit/api/once/20 | 117,154.571 | 7.7% |
| generated/api/once/100 | 5,724.37933 | 10.4% |
| update/api/once/1 | 5,148.2523 | 3.6% |
| erase/api/once/1 | 5,449.95265 | 5.3% |
| update/api/once/100 | 5,812.61367 | 6.4% |
| erase/api/once/100 | 5,490.163 | 5.4% |
| query/typed | 382.95421 | 2.5% |
| query/dynamic | 376.45879 | 1.2% |
| query/scalar | 107.93271 | 4.4% |
| query/tuple | 238.08048 | 2.5% |
| query/named | 318.20552 | 1.9% |
| query/runtime | 293.56145 | 1.5% |
| query/inner | 255.57698 | 6.5% |
| query/left | 282.14014 | 4.0% |
| query/grouped | 25,105.116 | 1.6% |
| query/in/1 | 7.15724 | 14.8% |
| query/in/16 | 19.61287 | 4.1% |
| query/in/256 | 217.04722 | 1.5% |
| stream/all | 34,918.44 | 0.9% |
| stream/first | 5.87212 | 1.6% |
| schema/single | 69.11316 | 9.7% |
| schema/multiple | 289.08163 | 3.3% |
| construct/typed | 0.01459 | 16.0% |
| construct/dynamic | 0.08102 | 2.9% |
| construct/resolve | 0.00161 | 4.1% |
| construct/projection | 0.01893 | 0.7% |
| construct/owned | 0.01531 | 1.3% |
| construct/in/1 | 0.02964 | 1.1% |
| construct/in/16 | 0.0361 | 1.9% |
| construct/in/256 | 0.20361 | 1.1% |
| construct/copy | 0.03948 | 1.3% |
| construct/move_pair | 0.00925 | 4.4% |

## Consumer compilation

Each time includes linking. Peak memory is the clean build's maximum RSS. Sizes are bytes.

| Case | Fields | Clean s | Rebuild s | Peak KiB | Object B | Executable B |
| --- | --- | --- | --- | --- | --- | --- |
| driver | 0 | 1.19 | 1.15 | 229336 | 6408 | 129608 |
| metadata | 5 | 1.47 | 1.41 | 272684 | 8320 | 151208 |
| metadata | 20 | 1.69 | 1.48 | 275672 | 10424 | 151208 |
| metadata | 100 | 1.82 | 1.82 | 315304 | 21624 | 159400 |
| mapping | 5 | 3.24 | 3.4 | 346520 | 125616 | 233816 |
| mapping | 20 | 3.5 | 3.18 | 341740 | 123280 | 229912 |
| mapping | 100 | 3.31 | 3.34 | 348740 | 143896 | 231824 |
| crud | 5 | 3.95 | 4.11 | 372676 | 156664 | 417584 |
| crud | 20 | 4.08 | 4.05 | 365892 | 167680 | 418792 |
| crud | 100 | 7.49 | 7.12 | 404744 | 347048 | 522440 |
| typed | 5 | 3.67 | 3.36 | 386524 | 110784 | 313392 |
| typed | 20 | 3.44 | 3.43 | 386780 | 114080 | 317488 |
| typed | 100 | 3.52 | 3.79 | 360004 | 137072 | 327320 |
| dynamic | 5 | 4.15 | 4.21 | 405332 | 146232 | 344760 |
| dynamic | 20 | 4.98 | 4.85 | 432808 | 268224 | 397792 |
| dynamic | 100 | 10.45 | 10.43 | 821184 | 858520 | 637760 |
| grouped | 5 | 2.58 | 2.6 | 371648 | 58624 | 261880 |
| grouped | 20 | 2.59 | 2.54 | 371388 | 60128 | 261880 |
| grouped | 100 | 2.83 | 2.85 | 351676 | 68128 | 270072 |
