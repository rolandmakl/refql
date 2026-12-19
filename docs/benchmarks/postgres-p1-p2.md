# PostgreSQL measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Server

Server 170012, libpq 170012. Google Benchmark v1.9.1, 2026-12-19T18:49:23+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 9000 |
| eager | 31444 |
| stream | 9084 |
| first | 9176 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 144.97213 | 3.0% |
| scan/native/once/1000 | 460.11609 | 0.8% |
| scan/native/once/100000 | 40,218.976 | 2.3% |
| wide/native/once | 1,558.46 | 0.4% |
| miss/native/once | 96.94294 | 8.0% |
| hit/native/once | 88.1896 | 5.5% |
| insert/native/once/1 | 1,535.98435 | 19.6% |
| insert/native/once/100 | 9,920.37067 | 33.0% |
| insert/native/once/1000 | 84,853.395 | 4.4% |
| insert/native/once/10000 | 806,023.653 | 14.5% |
| autocommit/native/once/20 | 29,305.441 | 7.7% |
| generated/native/once/100 | 14,931.53033 | 11.8% |
| update/native/once/1 | 1,416.6823 | 11.8% |
| erase/native/once/1 | 1,373.5958 | 5.0% |
| update/native/once/100 | 9,708.237 | 8.3% |
| erase/native/once/100 | 9,208.61633 | 5.2% |
| scan/driver/once/100 | 132.74378 | 5.9% |
| scan/driver/once/1000 | 480.67151 | 1.5% |
| scan/driver/once/100000 | 42,132.011 | 1.7% |
| wide/driver/once | 1,670.89439 | 2.3% |
| miss/driver/once | 76.47083 | 2.6% |
| hit/driver/once | 83.53195 | 9.8% |
| insert/driver/once/1 | 1,375.5498 | 5.6% |
| insert/driver/once/100 | 8,665.27167 | 3.5% |
| insert/driver/once/1000 | 73,743.657 | 6.9% |
| insert/driver/once/10000 | 766,943.626 | 10.0% |
| autocommit/driver/once/20 | 25,700.641 | 6.4% |
| generated/driver/once/100 | 18,047.30033 | 39.2% |
| update/driver/once/1 | 1,663.30195 | 10.7% |
| erase/driver/once/1 | 1,373.142 | 2.8% |
| update/driver/once/100 | 10,781.10067 | 7.8% |
| erase/driver/once/100 | 8,911.37967 | 11.3% |
| scan/mapping/once/100 | 129.0888 | 2.5% |
| scan/mapping/once/1000 | 519.80753 | 0.5% |
| scan/mapping/once/100000 | 46,312.995 | 0.3% |
| wide/mapping/once | 1,784.1745 | 2.5% |
| miss/mapping/once | 76.93179 | 1.4% |
| hit/mapping/once | 86.34828 | 7.2% |
| insert/mapping/once/1 | 1,485.3324 | 1.1% |
| insert/mapping/once/100 | 9,182.766 | 2.4% |
| insert/mapping/once/1000 | 75,207.604 | 3.4% |
| insert/mapping/once/10000 | 856,861 | 13.1% |
| autocommit/mapping/once/20 | 26,147.032 | 6.6% |
| scan/native/reuse/100 | 167.03867 | 3.6% |
| scan/native/reuse/1000 | 497.33218 | 12.0% |
| scan/native/reuse/100000 | 41,089.098 | 4.2% |
| wide/native/reuse | 1,541.60105 | 1.1% |
| miss/native/reuse | 46.74645 | 3.3% |
| hit/native/reuse | 50.37266 | 5.3% |
| insert/native/reuse/1 | 1,345.87995 | 1.3% |
| insert/native/reuse/100 | 6,763.02267 | 2.1% |
| insert/native/reuse/1000 | 51,639.065 | 2.8% |
| insert/native/reuse/10000 | 516,457.16 | 10.8% |
| autocommit/native/reuse/20 | 24,217.187 | 15.3% |
| generated/native/reuse/100 | 6,805.63367 | 8.7% |
| update/native/reuse/1 | 1,412.62465 | 26.9% |
| erase/native/reuse/1 | 1,888.8405 | 16.8% |
| update/native/reuse/100 | 7,465.14967 | 9.1% |
| erase/native/reuse/100 | 7,304.234 | 10.2% |
| scan/driver/reuse/100 | 127.79417 | 7.8% |
| scan/driver/reuse/1000 | 520.6568 | 12.9% |
| scan/driver/reuse/100000 | 42,129.095 | 3.8% |
| wide/driver/reuse | 1,676.98282 | 0.8% |
| miss/driver/reuse | 48.33122 | 1.7% |
| hit/driver/reuse | 50.61147 | 0.9% |
| insert/driver/reuse/1 | 1,378.4265 | 21.1% |
| insert/driver/reuse/100 | 12,127.59333 | 8.2% |
| insert/driver/reuse/1000 | 55,680.907 | 7.3% |
| insert/driver/reuse/10000 | 535,032.312 | 1.6% |
| autocommit/driver/reuse/20 | 24,577.708 | 7.6% |
| generated/driver/reuse/100 | 6,776.79467 | 6.4% |
| update/driver/reuse/1 | 1,976.1054 | 18.8% |
| erase/driver/reuse/1 | 1,540.1579 | 4.6% |
| update/driver/reuse/100 | 8,503.03133 | 4.8% |
| erase/driver/reuse/100 | 7,573.088 | 13.0% |
| scan/mapping/reuse/100 | 139.93498 | 3.8% |
| scan/mapping/reuse/1000 | 514.40739 | 1.0% |
| scan/mapping/reuse/100000 | 45,845.902 | 11.7% |
| wide/mapping/reuse | 1,826.3983 | 9.2% |
| miss/mapping/reuse | 74.07715 | 15.0% |
| hit/mapping/reuse | 71.13836 | 19.0% |
| insert/mapping/reuse/1 | 1,622.4364 | 11.5% |
| insert/mapping/reuse/100 | 7,283.76833 | 8.0% |
| insert/mapping/reuse/1000 | 58,017.98 | 12.0% |
| insert/mapping/reuse/10000 | 616,785.013 | 10.8% |
| autocommit/mapping/reuse/20 | 23,862.902 | 9.9% |
| scan/api/once/100 | 142.0935 | 1.2% |
| scan/api/once/1000 | 497.715 | 0.7% |
| scan/api/once/100000 | 43,672.11 | 4.0% |
| miss/api/once | 80.29211 | 0.6% |
| hit/api/once | 77.99985 | 3.1% |
| insert/api/once/1 | 1,472.8159 | 10.7% |
| insert/api/once/100 | 8,585.22033 | 2.8% |
| insert/api/once/1000 | 119,865.435 | 18.4% |
| insert/api/once/10000 | 850,939.793 | 13.7% |
| autocommit/api/once/20 | 25,763.314 | 6.8% |
| generated/api/once/100 | 9,753.44667 | 5.9% |
| update/api/once/1 | 1,419.00855 | 6.6% |
| erase/api/once/1 | 1,447.1549 | 7.7% |
| update/api/once/100 | 11,233.8 | 7.7% |
| erase/api/once/100 | 9,162.458 | 8.4% |
| miss/api/reuse | 50.7249 | 8.7% |
| hit/api/reuse | 51.8121 | 10.5% |
| insert/api/reuse/1 | 1,419.9465 | 3.6% |
| insert/api/reuse/100 | 7,148.84533 | 7.0% |
| insert/api/reuse/1000 | 54,253.822 | 5.9% |
| insert/api/reuse/10000 | 576,382.503 | 17.2% |
| autocommit/api/reuse/20 | 25,502.096 | 19.8% |
| generated/api/reuse/100 | 7,316.805 | 7.5% |
| update/api/reuse/1 | 1,388.62745 | 8.8% |
| erase/api/reuse/1 | 1,592.83525 | 10.1% |
| update/api/reuse/100 | 9,544.561 | 33.6% |
| erase/api/reuse/100 | 6,557.869 | 2.7% |
| application/native/1 | 201.61119 | 4.2% |
| application/api/1 | 226.33122 | 1.7% |
| application/native/1000 | 977.92862 | 0.4% |
| application/api/1000 | 1,031.40475 | 2.0% |
| application/native/100000 | 83,143.958 | 1.3% |
| application/api/100000 | 88,245.998 | 1.0% |
| query/typed | 491.06008 | 2.3% |
| query/dynamic | 498.14242 | 1.8% |
| query/scalar | 255.67866 | 0.2% |
| query/tuple | 440.66778 | 2.1% |
| query/named | 461.4994 | 1.7% |
| query/runtime | 552.97906 | 7.4% |
| query/inner | 649.425 | 4.0% |
| query/left | 854.63898 | 15.2% |
| query/grouped | 9,465.20067 | 0.9% |
| query/in/1 | 87.34588 | 6.8% |
| query/in/16 | 108.15073 | 2.6% |
| query/in/256 | 340.43291 | 2.9% |
| stream/all | 25,234.433 | 0.6% |
| stream/first | 30,652.577 | 2.0% |
| schema/single | 2,967.71289 | 7.8% |
| schema/multiple | 11,717.282 | 3.5% |
| construct/typed | 0.01405 | 1.5% |
| construct/dynamic | 0.07104 | 0.6% |
| construct/resolve | 0.00162 | 2.2% |
| construct/projection | 0.01845 | 1.0% |
| construct/owned | 0.01509 | 0.7% |
| construct/in/1 | 0.03186 | 18.2% |
| construct/in/16 | 0.03627 | 9.8% |
| construct/in/256 | 0.20426 | 1.5% |
| construct/copy | 0.04229 | 3.8% |
| construct/move_pair | 0.00944 | 1.4% |
