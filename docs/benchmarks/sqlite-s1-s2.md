# SQLite measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Memory

SQLite 3.46.1, journal mode memory, synchronous 2. Google Benchmark v1.9.1, 2026-12-19T19:22:21+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 21356 |
| eager | 24344 |
| stream | 21488 |
| first | 21440 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 22.71311 | 3.6% |
| scan/native/once/1000 | 286.8018 | 34.0% |
| scan/native/once/100000 | 21,623.498 | 2.7% |
| wide/native/once | 794.79954 | 2.1% |
| miss/native/once | 2.1933 | 1.0% |
| hit/native/once | 2.4678 | 2.0% |
| insert/native/once/1 | 5.45795 | 25.6% |
| insert/native/once/100 | 376.72667 | 3.5% |
| insert/native/once/1000 | 3,832.204 | 2.3% |
| insert/native/once/10000 | 40,832.605 | 3.6% |
| autocommit/native/once/20 | 78.598 | 23.7% |
| generated/native/once/100 | 304.419 | 35.0% |
| update/native/once/1 | 3.2198 | 17.7% |
| erase/native/once/1 | 3.28785 | 3.5% |
| update/native/once/100 | 179.20267 | 0.2% |
| erase/native/once/100 | 135.333 | 2.8% |
| scan/driver/once/100 | 28.70057 | 21.9% |
| scan/driver/once/1000 | 255.84207 | 37.8% |
| scan/driver/once/100000 | 26,551.401 | 3.8% |
| wide/driver/once | 927.1172 | 8.2% |
| miss/driver/once | 2.31316 | 3.5% |
| hit/driver/once | 2.44646 | 2.5% |
| insert/driver/once/1 | 5.1653 | 44.6% |
| insert/driver/once/100 | 375.68733 | 16.8% |
| insert/driver/once/1000 | 3,943.838 | 13.0% |
| insert/driver/once/10000 | 40,405.417 | 1.9% |
| autocommit/driver/once/20 | 77.011 | 22.3% |
| generated/driver/once/100 | 328.801 | 22.4% |
| update/driver/once/1 | 3.15625 | 7.7% |
| erase/driver/once/1 | 3.1855 | 7.1% |
| update/driver/once/100 | 170.85967 | 2.4% |
| erase/driver/once/100 | 138.64433 | 5.1% |
| scan/mapping/once/100 | 36.34587 | 2.7% |
| scan/mapping/once/1000 | 312.40942 | 3.1% |
| scan/mapping/once/100000 | 32,782.235 | 1.2% |
| wide/mapping/once | 1,163.74213 | 2.7% |
| miss/mapping/once | 2.248 | 2.3% |
| hit/mapping/once | 2.61248 | 4.6% |
| insert/mapping/once/1 | 5.2863 | 21.4% |
| insert/mapping/once/100 | 400.04167 | 18.1% |
| insert/mapping/once/1000 | 3,933.172 | 4.6% |
| insert/mapping/once/10000 | 39,674.055 | 1.7% |
| autocommit/mapping/once/20 | 107.155 | 90.4% |
| scan/native/reuse/100 | 18.96832 | 4.6% |
| scan/native/reuse/1000 | 176.74479 | 0.9% |
| scan/native/reuse/100000 | 20,412.368 | 12.2% |
| wide/native/reuse | 754.8877 | 2.3% |
| miss/native/reuse | 0.35011 | 1.7% |
| hit/native/reuse | 0.62095 | 2.2% |
| insert/native/reuse/1 | 3.52675 | 17.8% |
| insert/native/reuse/100 | 255.37867 | 24.2% |
| insert/native/reuse/1000 | 2,265.211 | 5.4% |
| insert/native/reuse/10000 | 21,114.605 | 9.0% |
| autocommit/native/reuse/20 | 41.633 | 27.3% |
| generated/native/reuse/100 | 183.08033 | 13.0% |
| update/native/reuse/1 | 2.0494 | 7.8% |
| erase/native/reuse/1 | 3.1154 | 57.5% |
| update/native/reuse/100 | 53.56133 | 38.3% |
| erase/native/reuse/100 | 35.93367 | 10.5% |
| scan/driver/reuse/100 | 24.14951 | 7.3% |
| scan/driver/reuse/1000 | 232.98261 | 1.4% |
| scan/driver/reuse/100000 | 26,324.504 | 2.6% |
| wide/driver/reuse | 908.67365 | 20.8% |
| miss/driver/reuse | 0.46776 | 17.1% |
| hit/driver/reuse | 0.76645 | 19.3% |
| insert/driver/reuse/1 | 4.0402 | 29.1% |
| insert/driver/reuse/100 | 213.009 | 1.5% |
| insert/driver/reuse/1000 | 2,163.569 | 3.9% |
| insert/driver/reuse/10000 | 24,230.568 | 5.9% |
| autocommit/driver/reuse/20 | 63.119 | 65.6% |
| generated/driver/reuse/100 | 199.384 | 26.5% |
| update/driver/reuse/1 | 2.6069 | 66.2% |
| erase/driver/reuse/1 | 2.84545 | 11.4% |
| update/driver/reuse/100 | 66.27967 | 11.8% |
| erase/driver/reuse/100 | 39.50767 | 12.6% |
| scan/mapping/reuse/100 | 35.12384 | 6.4% |
| scan/mapping/reuse/1000 | 318.86464 | 7.3% |
| scan/mapping/reuse/100000 | 33,483.355 | 4.6% |
| wide/mapping/reuse | 1,272.26288 | 13.3% |
| miss/mapping/reuse | 0.37954 | 0.2% |
| hit/mapping/reuse | 0.78626 | 1.6% |
| insert/mapping/reuse/1 | 3.4669 | 25.4% |
| insert/mapping/reuse/100 | 205.893 | 4.4% |
| insert/mapping/reuse/1000 | 2,103.868 | 1.7% |
| insert/mapping/reuse/10000 | 21,256.698 | 1.3% |
| autocommit/mapping/reuse/20 | 41.628 | 15.4% |
| scan/api/once/100 | 29.77975 | 3.2% |
| scan/api/once/1000 | 244.50035 | 2.2% |
| scan/api/once/100000 | 25,840.867 | 2.5% |
| miss/api/once | 2.96872 | 4.9% |
| hit/api/once | 3.35512 | 3.2% |
| insert/api/once/1 | 5.40445 | 19.9% |
| insert/api/once/100 | 439.06533 | 2.4% |
| insert/api/once/1000 | 4,255.096 | 2.9% |
| insert/api/once/10000 | 43,776.596 | 1.3% |
| autocommit/api/once/20 | 85.096 | 17.7% |
| generated/api/once/100 | 343.31233 | 1.7% |
| update/api/once/1 | 4.3111 | 72.1% |
| erase/api/once/1 | 3.7725 | 42.3% |
| update/api/once/100 | 230.62467 | 14.9% |
| erase/api/once/100 | 163.948 | 2.3% |
| miss/api/reuse | 0.354 | 1.7% |
| hit/api/reuse | 0.74927 | 2.2% |
| insert/api/reuse/1 | 3.69865 | 107.6% |
| insert/api/reuse/100 | 194.99567 | 2.6% |
| insert/api/reuse/1000 | 2,006.401 | 0.4% |
| insert/api/reuse/10000 | 21,268.038 | 1.5% |
| autocommit/api/reuse/20 | 52.651 | 13.9% |
| generated/api/reuse/100 | 152.82733 | 1.6% |
| update/api/reuse/1 | 1.93695 | 5.5% |
| erase/api/reuse/1 | 2.2104 | 2.7% |
| update/api/reuse/100 | 53.35 | 4.1% |
| erase/api/reuse/100 | 36.17833 | 1.4% |
| application/native/1 | 7.23139 | 1.2% |
| application/api/1 | 9.74045 | 4.0% |
| application/native/1000 | 557.62547 | 1.5% |
| application/api/1000 | 611.88055 | 6.4% |
| application/native/100000 | 57,174.487 | 0.6% |
| application/api/100000 | 63,542.673 | 0.5% |
| query/typed | 242.77581 | 3.6% |
| query/dynamic | 248.93026 | 2.2% |
| query/scalar | 86.06548 | 1.7% |
| query/tuple | 207.08561 | 2.5% |
| query/named | 204.31555 | 3.8% |
| query/runtime | 251.95028 | 6.1% |
| query/inner | 208.00319 | 0.2% |
| query/left | 218.25212 | 1.6% |
| query/grouped | 21,751.385 | 0.5% |
| query/in/1 | 3.59595 | 7.0% |
| query/in/16 | 14.30136 | 16.5% |
| query/in/256 | 172.36748 | 4.7% |
| stream/all | 21,967.179 | 2.1% |
| stream/first | 3.53214 | 1.9% |
| schema/single | 46.21241 | 19.4% |
| schema/multiple | 158.94714 | 3.6% |
| construct/typed | 0.01299 | 0.7% |
| construct/dynamic | 0.06622 | 1.7% |
| construct/resolve | 0.00166 | 24.9% |
| construct/projection | 0.01869 | 1.6% |
| construct/owned | 0.02369 | 23.2% |
| construct/in/1 | 0.0316 | 13.2% |
| construct/in/16 | 0.03501 | 1.0% |
| construct/in/256 | 0.20167 | 10.4% |
| construct/copy | 0.03891 | 32.7% |
| construct/move_pair | 0.00907 | 3.1% |

## File

SQLite 3.46.1, journal mode delete, synchronous 2. Google Benchmark v1.9.1, 2026-12-19T19:22:30+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 8220 |
| eager | 18604 |
| stream | 8136 |
| first | 8136 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 23.7625 | 4.0% |
| scan/native/once/1000 | 184.19052 | 2.9% |
| scan/native/once/100000 | 22,111.611 | 3.8% |
| wide/native/once | 684.68398 | 4.2% |
| miss/native/once | 3.85879 | 1.9% |
| hit/native/once | 4.0937 | 2.8% |
| insert/native/once/1 | 5,097.75555 | 6.4% |
| insert/native/once/100 | 5,956.49867 | 3.3% |
| insert/native/once/1000 | 8,923.19 | 6.1% |
| insert/native/once/10000 | 43,790.767 | 4.1% |
| autocommit/native/once/20 | 99,967.211 | 3.6% |
| generated/native/once/100 | 5,781.09167 | 5.5% |
| update/native/once/1 | 5,081.79835 | 2.9% |
| erase/native/once/1 | 5,760.2208 | 4.2% |
| update/native/once/100 | 6,959.45367 | 14.0% |
| erase/native/once/100 | 4,510.62233 | 15.2% |
| scan/driver/once/100 | 34.59599 | 3.7% |
| scan/driver/once/1000 | 253.35181 | 2.7% |
| scan/driver/once/100000 | 27,770.897 | 7.3% |
| wide/driver/once | 952.39916 | 9.4% |
| miss/driver/once | 5.85297 | 7.8% |
| hit/driver/once | 5.29649 | 18.8% |
| insert/driver/once/1 | 5,067.37965 | 2.9% |
| insert/driver/once/100 | 6,188.409 | 26.2% |
| insert/driver/once/1000 | 8,670.813 | 5.5% |
| insert/driver/once/10000 | 45,868.274 | 3.1% |
| autocommit/driver/once/20 | 105,435.693 | 14.6% |
| generated/driver/once/100 | 5,772.8 | 12.6% |
| update/driver/once/1 | 5,422.0519 | 4.2% |
| erase/driver/once/1 | 5,114.7217 | 2.0% |
| update/driver/once/100 | 5,460.505 | 9.5% |
| erase/driver/once/100 | 5,049.07267 | 25.7% |
| scan/mapping/once/100 | 37.05155 | 1.8% |
| scan/mapping/once/1000 | 312.16283 | 2.2% |
| scan/mapping/once/100000 | 35,401.157 | 1.6% |
| wide/mapping/once | 1,127.12552 | 16.4% |
| miss/mapping/once | 4.53476 | 13.7% |
| hit/mapping/once | 5.11066 | 14.8% |
| insert/mapping/once/1 | 6,757.79645 | 14.2% |
| insert/mapping/once/100 | 5,064.31533 | 5.7% |
| insert/mapping/once/1000 | 8,586.818 | 1.6% |
| insert/mapping/once/10000 | 45,314.591 | 2.4% |
| autocommit/mapping/once/20 | 108,013.581 | 12.1% |
| scan/native/reuse/100 | 24.51753 | 10.7% |
| scan/native/reuse/1000 | 198.44271 | 36.2% |
| scan/native/reuse/100000 | 22,712.713 | 1.9% |
| wide/native/reuse | 670.51735 | 4.7% |
| miss/native/reuse | 2.00271 | 4.6% |
| hit/native/reuse | 2.25235 | 1.8% |
| insert/native/reuse/1 | 5,212.545 | 6.4% |
| insert/native/reuse/100 | 5,713.38867 | 1.4% |
| insert/native/reuse/1000 | 6,992.35 | 7.8% |
| insert/native/reuse/10000 | 26,500.151 | 4.4% |
| autocommit/native/reuse/20 | 100,954.668 | 3.0% |
| generated/native/reuse/100 | 5,702.73267 | 7.2% |
| update/native/reuse/1 | 6,151.7561 | 14.7% |
| erase/native/reuse/1 | 5,395.50245 | 8.8% |
| update/native/reuse/100 | 5,086.26567 | 7.2% |
| erase/native/reuse/100 | 5,018.007 | 6.2% |
| scan/driver/reuse/100 | 26.91669 | 1.2% |
| scan/driver/reuse/1000 | 239.06614 | 5.0% |
| scan/driver/reuse/100000 | 28,556.041 | 20.6% |
| wide/driver/reuse | 869.13788 | 2.0% |
| miss/driver/reuse | 1.91181 | 6.8% |
| hit/driver/reuse | 2.3205 | 0.2% |
| insert/driver/reuse/1 | 5,304.3123 | 15.7% |
| insert/driver/reuse/100 | 5,018.456 | 0.5% |
| insert/driver/reuse/1000 | 6,559.919 | 22.0% |
| insert/driver/reuse/10000 | 25,847.978 | 6.9% |
| autocommit/driver/reuse/20 | 99,755.608 | 2.5% |
| generated/driver/reuse/100 | 5,265.78767 | 7.5% |
| update/driver/reuse/1 | 5,306.0581 | 1.7% |
| erase/driver/reuse/1 | 5,589.40445 | 3.2% |
| update/driver/reuse/100 | 5,853.54833 | 8.6% |
| erase/driver/reuse/100 | 7,026.07467 | 10.0% |
| scan/mapping/reuse/100 | 36.14404 | 6.7% |
| scan/mapping/reuse/1000 | 385.02692 | 9.6% |
| scan/mapping/reuse/100000 | 35,295.05 | 2.7% |
| wide/mapping/reuse | 1,202.96846 | 12.3% |
| miss/mapping/reuse | 1.91258 | 2.6% |
| hit/mapping/reuse | 3.09567 | 12.4% |
| insert/mapping/reuse/1 | 5,161.98985 | 2.7% |
| insert/mapping/reuse/100 | 6,148.23967 | 4.5% |
| insert/mapping/reuse/1000 | 7,320.633 | 8.3% |
| insert/mapping/reuse/10000 | 26,734.948 | 26.8% |
| autocommit/mapping/reuse/20 | 101,547.373 | 4.5% |
| scan/api/once/100 | 33.83846 | 3.1% |
| scan/api/once/1000 | 278.54819 | 4.4% |
| scan/api/once/100000 | 29,889.543 | 4.7% |
| miss/api/once | 4.97124 | 2.0% |
| hit/api/once | 5.46008 | 4.7% |
| insert/api/once/1 | 5,762.79615 | 2.4% |
| insert/api/once/100 | 5,797.49 | 5.0% |
| insert/api/once/1000 | 10,005.505 | 25.4% |
| insert/api/once/10000 | 52,566.945 | 2.7% |
| autocommit/api/once/20 | 116,709.235 | 2.5% |
| generated/api/once/100 | 6,796.00233 | 10.7% |
| update/api/once/1 | 7,040.19375 | 14.2% |
| erase/api/once/1 | 5,514.09865 | 8.8% |
| update/api/once/100 | 5,825.729 | 7.8% |
| erase/api/once/100 | 5,501.35833 | 7.3% |
| miss/api/reuse | 2.32329 | 17.5% |
| hit/api/reuse | 2.45503 | 3.2% |
| insert/api/reuse/1 | 5,077.69905 | 2.5% |
| insert/api/reuse/100 | 5,232.57067 | 7.9% |
| insert/api/reuse/1000 | 8,128.795 | 16.7% |
| insert/api/reuse/10000 | 25,461.493 | 9.9% |
| autocommit/api/reuse/20 | 103,597.108 | 6.3% |
| generated/api/reuse/100 | 5,000.33233 | 6.8% |
| update/api/reuse/1 | 5,412.9758 | 9.8% |
| erase/api/reuse/1 | 5,792.28325 | 4.9% |
| update/api/reuse/100 | 5,848.76533 | 6.9% |
| erase/api/reuse/100 | 8,342.22 | 31.9% |
| application/native/1 | 11.99263 | 5.6% |
| application/api/1 | 14.37995 | 3.1% |
| application/native/1000 | 709.85248 | 9.1% |
| application/api/1000 | 691.93358 | 15.3% |
| application/native/100000 | 62,343.734 | 2.1% |
| application/api/100000 | 70,020.728 | 8.5% |
| query/typed | 258.07087 | 3.1% |
| query/dynamic | 260.00589 | 1.3% |
| query/scalar | 96.575 | 3.0% |
| query/tuple | 229.69295 | 1.7% |
| query/named | 226.50622 | 2.5% |
| query/runtime | 262.36892 | 5.0% |
| query/inner | 218.72747 | 4.6% |
| query/left | 237.08309 | 2.6% |
| query/grouped | 24,405.634 | 4.4% |
| query/in/1 | 5.49443 | 6.4% |
| query/in/16 | 16.65115 | 0.9% |
| query/in/256 | 188.4211 | 4.2% |
| stream/all | 23,937.352 | 7.2% |
| stream/first | 5.79965 | 2.4% |
| schema/single | 57.98632 | 8.6% |
| schema/multiple | 226.00672 | 8.5% |
| construct/typed | 0.01366 | 2.9% |
| construct/dynamic | 0.07123 | 0.7% |
| construct/resolve | 0.00161 | 3.0% |
| construct/projection | 0.01936 | 46.3% |
| construct/owned | 0.01562 | 2.9% |
| construct/in/1 | 0.02896 | 6.2% |
| construct/in/16 | 0.03371 | 2.7% |
| construct/in/256 | 0.18855 | 1.2% |
| construct/copy | 0.03907 | 6.5% |
| construct/move_pair | 0.00896 | 2.2% |
