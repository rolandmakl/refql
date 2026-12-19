# PostgreSQL measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Server

Server 170012, libpq 170012. Google Benchmark v1.9.1, 2026-12-19T20:43:48+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 9088 |
| eager | 31460 |
| stream | 9276 |
| first | 9348 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 100.28114 | 10.9% |
| scan/native/once/1000 | 414.05462 | 0.9% |
| scan/native/once/100000 | 36,435.942 | 2.5% |
| wide/native/once | 1,412.64872 | 2.8% |
| miss/native/once | 67.11893 | 9.4% |
| hit/native/once | 60.4879 | 24.6% |
| insert/native/once/1 | 1,339.90285 | 12.1% |
| insert/native/once/100 | 11,405.646 | 10.2% |
| insert/native/once/1000 | 112,455.055 | 1.6% |
| insert/native/once/10000 | 651,088.721 | 13.6% |
| autocommit/native/once/20 | 23,645.6 | 5.4% |
| generated/native/once/100 | 7,657.92833 | 3.5% |
| update/native/once/1 | 1,365.73275 | 18.0% |
| erase/native/once/1 | 1,786.9331 | 15.8% |
| update/native/once/100 | 9,919.37767 | 22.4% |
| erase/native/once/100 | 10,129.88067 | 15.9% |
| scan/driver/once/100 | 97.97253 | 11.1% |
| scan/driver/once/1000 | 430.28347 | 1.0% |
| scan/driver/once/100000 | 43,834.874 | 4.7% |
| wide/driver/once | 1,546.59118 | 5.1% |
| miss/driver/once | 63.5719 | 4.3% |
| hit/driver/once | 65.74527 | 6.6% |
| insert/driver/once/1 | 1,378.25455 | 2.4% |
| insert/driver/once/100 | 7,865.144 | 4.7% |
| insert/driver/once/1000 | 64,224.702 | 4.1% |
| insert/driver/once/10000 | 605,428.669 | 0.2% |
| autocommit/driver/once/20 | 25,011.939 | 8.7% |
| generated/driver/once/100 | 7,759.82233 | 6.0% |
| update/driver/once/1 | 1,365.985 | 0.7% |
| erase/driver/once/1 | 1,394.78 | 10.8% |
| update/driver/once/100 | 7,985.411 | 5.5% |
| erase/driver/once/100 | 7,576.07767 | 19.7% |
| scan/mapping/once/100 | 129.91049 | 14.4% |
| scan/mapping/once/1000 | 490.81615 | 5.3% |
| scan/mapping/once/100000 | 41,669.002 | 4.2% |
| wide/mapping/once | 1,917.667 | 30.8% |
| miss/mapping/once | 79.298 | 17.1% |
| hit/mapping/once | 73.23608 | 20.7% |
| insert/mapping/once/1 | 1,914.1543 | 20.6% |
| insert/mapping/once/100 | 8,587.34433 | 29.7% |
| insert/mapping/once/1000 | 58,659.305 | 26.7% |
| insert/mapping/once/10000 | 621,896.549 | 2.4% |
| autocommit/mapping/once/20 | 26,970.768 | 12.3% |
| scan/native/reuse/100 | 100.4754 | 13.2% |
| scan/native/reuse/1000 | 405.66066 | 4.4% |
| scan/native/reuse/100000 | 36,299.548 | 0.5% |
| wide/native/reuse | 1,377.1 | 5.0% |
| miss/native/reuse | 46.85636 | 6.9% |
| hit/native/reuse | 44.07285 | 5.7% |
| insert/native/reuse/1 | 1,335.70055 | 3.5% |
| insert/native/reuse/100 | 6,423.37933 | 14.3% |
| insert/native/reuse/1000 | 56,005.592 | 7.1% |
| insert/native/reuse/10000 | 518,804.891 | 6.6% |
| autocommit/native/reuse/20 | 26,569.699 | 15.2% |
| generated/native/reuse/100 | 5,592.679 | 2.4% |
| update/native/reuse/1 | 1,449.5392 | 6.1% |
| erase/native/reuse/1 | 1,298.3436 | 11.1% |
| update/native/reuse/100 | 6,578.51133 | 10.8% |
| erase/native/reuse/100 | 5,841.87833 | 8.1% |
| scan/driver/reuse/100 | 107.03117 | 13.2% |
| scan/driver/reuse/1000 | 424.53417 | 2.0% |
| scan/driver/reuse/100000 | 40,144.651 | 3.3% |
| wide/driver/reuse | 1,571.96806 | 0.9% |
| miss/driver/reuse | 38.58536 | 8.6% |
| hit/driver/reuse | 40.39368 | 9.1% |
| insert/driver/reuse/1 | 1,674.32475 | 11.6% |
| insert/driver/reuse/100 | 11,155.06967 | 8.2% |
| insert/driver/reuse/1000 | 90,912.99 | 2.6% |
| insert/driver/reuse/10000 | 495,113.04 | 16.4% |
| autocommit/driver/reuse/20 | 23,803.618 | 10.6% |
| generated/driver/reuse/100 | 7,166.71633 | 34.0% |
| update/driver/reuse/1 | 1,428.67235 | 13.6% |
| erase/driver/reuse/1 | 1,285.5151 | 2.3% |
| update/driver/reuse/100 | 7,852.31767 | 10.4% |
| erase/driver/reuse/100 | 10,965.319 | 31.4% |
| scan/mapping/reuse/100 | 122.21487 | 20.3% |
| scan/mapping/reuse/1000 | 503.80817 | 5.6% |
| scan/mapping/reuse/100000 | 43,547.623 | 4.7% |
| wide/mapping/reuse | 1,843.97188 | 7.5% |
| miss/mapping/reuse | 38.60655 | 41.1% |
| hit/mapping/reuse | 41.03771 | 3.5% |
| insert/mapping/reuse/1 | 1,332.51585 | 5.9% |
| insert/mapping/reuse/100 | 5,969.59433 | 15.2% |
| insert/mapping/reuse/1000 | 48,695.113 | 9.3% |
| insert/mapping/reuse/10000 | 477,023.154 | 0.6% |
| autocommit/mapping/reuse/20 | 23,806.214 | 7.8% |
| scan/api/once/100 | 119.04254 | 2.1% |
| scan/api/once/1000 | 431.97178 | 1.4% |
| scan/api/once/100000 | 38,013.799 | 4.1% |
| miss/api/once | 66.8977 | 11.9% |
| hit/api/once | 76.16325 | 9.2% |
| insert/api/once/1 | 1,387.9618 | 7.2% |
| insert/api/once/100 | 7,809.75033 | 8.2% |
| insert/api/once/1000 | 65,021.355 | 6.2% |
| insert/api/once/10000 | 661,830.252 | 5.3% |
| autocommit/api/once/20 | 24,186.834 | 2.6% |
| generated/api/once/100 | 12,827.03 | 9.3% |
| update/api/once/1 | 1,514.4019 | 5.3% |
| erase/api/once/1 | 1,608.37995 | 2.5% |
| update/api/once/100 | 13,334.62267 | 4.2% |
| erase/api/once/100 | 12,471.196 | 9.8% |
| miss/api/reuse | 81.82814 | 6.4% |
| hit/api/reuse | 85.23009 | 0.4% |
| insert/api/reuse/1 | 1,536.15095 | 0.8% |
| insert/api/reuse/100 | 10,292.454 | 2.9% |
| insert/api/reuse/1000 | 92,844.158 | 4.5% |
| insert/api/reuse/10000 | 475,901.386 | 24.8% |
| autocommit/api/reuse/20 | 23,405.442 | 3.2% |
| generated/api/reuse/100 | 6,128.967 | 4.8% |
| update/api/reuse/1 | 2,463.2067 | 17.8% |
| erase/api/reuse/1 | 1,631.3012 | 34.7% |
| update/api/reuse/100 | 6,231.14 | 48.4% |
| erase/api/reuse/100 | 5,005.97867 | 3.6% |
| bulk/once/100 | 1,651.711 | 14.3% |
| bulk/reuse/100 | 2,656.25567 | 9.8% |
| bulk/once/1000 | 6,361.229 | 17.8% |
| bulk/reuse/1000 | 3,774.893 | 4.2% |
| bulk/once/10000 | 27,628.855 | 26.1% |
| bulk/reuse/10000 | 30,946.787 | 3.4% |
| scan/decoder/reuse/100 | 111.50542 | 4.5% |
| scan/decoder/reuse/1000 | 429.02258 | 0.6% |
| scan/decoder/reuse/100000 | 39,958.722 | 4.8% |
| wide/decoder/reuse | 1,575.68472 | 3.9% |
| application/native/1 | 169.11616 | 14.3% |
| application/api/1 | 167.2444 | 9.8% |
| application/native/1000 | 867.15548 | 2.3% |
| application/api/1000 | 996.44194 | 3.1% |
| application/native/100000 | 78,907.037 | 0.3% |
| application/api/100000 | 82,830.202 | 1.4% |
| projection/owning/integers/1 | 82.29412 | 5.7% |
| projection/batch/integers/1 | 79.45359 | 4.4% |
| projection/owning/text/1 | 99.56948 | 32.3% |
| projection/batch/text/1 | 74.03776 | 6.5% |
| projection/owning/integers/1000 | 350.4333 | 4.2% |
| projection/batch/integers/1000 | 355.34901 | 2.2% |
| projection/owning/text/1000 | 414.97451 | 2.2% |
| projection/batch/text/1000 | 422.41954 | 6.4% |
| projection/owning/integers/100000 | 33,102.548 | 39.0% |
| projection/batch/integers/100000 | 26,436.446 | 6.0% |
| projection/owning/text/100000 | 47,305.805 | 2.9% |
| projection/batch/text/100000 | 36,965.447 | 3.1% |
| projection/fields/2 | 6.19679 | 4.0% |
| projection/slots/2 | 8.93011 | 21.8% |
| projection/fields/8 | 38.33876 | 13.0% |
| projection/slots/8 | 28.36081 | 2.0% |
| projection/fields/16 | 90.27095 | 2.6% |
| projection/slots/16 | 52.85645 | 5.8% |
| projection/fields/32 | 300.09628 | 4.3% |
| projection/slots/32 | 102.93008 | 3.3% |
| query/typed | 575.49572 | 9.3% |
| query/dynamic | 445.48585 | 3.6% |
| query/scalar | 233.72529 | 8.7% |
| query/tuple | 428.56367 | 5.7% |
| query/named | 416.76692 | 1.2% |
| query/runtime | 435.51769 | 1.5% |
| query/inner | 514.2112 | 0.9% |
| query/left | 493.92404 | 6.5% |
| query/grouped | 9,020.18867 | 2.9% |
| query/in/1 | 72.70479 | 6.0% |
| query/in/16 | 100.28267 | 8.2% |
| query/in/256 | 304.798 | 6.4% |
| stream/all | 24,762.451 | 3.0% |
| stream/first | 26,707.328 | 2.7% |
| schema/single | 2,566.37209 | 2.3% |
| schema/multiple | 10,191.902 | 3.2% |
| construct/typed | 0.01318 | 2.2% |
| construct/dynamic | 0.06701 | 2.5% |
| construct/resolve | 0.00149 | 1.0% |
| construct/projection | 0.01751 | 1.1% |
| construct/owned | 0.0151 | 1.6% |
| construct/in/1 | 0.02717 | 2.3% |
| construct/in/16 | 0.034 | 1.6% |
| construct/in/256 | 0.18997 | 3.1% |
| construct/copy | 0.03567 | 1.3% |
| construct/move_pair | 0.00851 | 2.3% |
