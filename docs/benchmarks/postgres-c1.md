# PostgreSQL measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Server

Server 170012, libpq 170012. Google Benchmark v1.9.1, 2026-12-19T20:06:57+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 9232 |
| eager | 31512 |
| stream | 9168 |
| first | 9188 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 108.64638 | 8.7% |
| scan/native/once/1000 | 440.14786 | 25.6% |
| scan/native/once/100000 | 38,691.724 | 9.8% |
| wide/native/once | 1,561.28729 | 3.3% |
| miss/native/once | 67.47327 | 8.4% |
| hit/native/once | 62.4611 | 4.1% |
| insert/native/once/1 | 1,300.3028 | 3.3% |
| insert/native/once/100 | 8,336.276 | 46.1% |
| insert/native/once/1000 | 66,971.572 | 16.4% |
| insert/native/once/10000 | 699,679.246 | 2.3% |
| autocommit/native/once/20 | 27,024.44 | 5.7% |
| generated/native/once/100 | 10,256.28233 | 9.4% |
| update/native/once/1 | 1,632.439 | 32.6% |
| erase/native/once/1 | 1,608.62525 | 19.6% |
| update/native/once/100 | 8,836.901 | 10.0% |
| erase/native/once/100 | 7,496.675 | 7.9% |
| scan/driver/once/100 | 114.66646 | 6.6% |
| scan/driver/once/1000 | 443.29741 | 4.2% |
| scan/driver/once/100000 | 41,709.841 | 11.3% |
| wide/driver/once | 1,883.20624 | 8.1% |
| miss/driver/once | 65.37302 | 2.2% |
| hit/driver/once | 70.73573 | 17.5% |
| insert/driver/once/1 | 1,369.00655 | 6.7% |
| insert/driver/once/100 | 11,659.09933 | 21.8% |
| insert/driver/once/1000 | 61,015.556 | 16.2% |
| insert/driver/once/10000 | 648,168.815 | 5.5% |
| autocommit/driver/once/20 | 26,881.042 | 8.6% |
| generated/driver/once/100 | 13,121.55433 | 32.9% |
| update/driver/once/1 | 1,380.93305 | 6.4% |
| erase/driver/once/1 | 1,407.7614 | 6.5% |
| update/driver/once/100 | 8,208.63967 | 15.5% |
| erase/driver/once/100 | 7,388.83933 | 16.2% |
| scan/mapping/once/100 | 110.63613 | 8.4% |
| scan/mapping/once/1000 | 520.85683 | 3.3% |
| scan/mapping/once/100000 | 43,927.029 | 0.4% |
| wide/mapping/once | 1,688.77971 | 1.8% |
| miss/mapping/once | 56.16407 | 11.6% |
| hit/mapping/once | 72.48432 | 47.7% |
| insert/mapping/once/1 | 1,320.2213 | 1.7% |
| insert/mapping/once/100 | 7,400.98567 | 4.7% |
| insert/mapping/once/1000 | 69,285.473 | 29.2% |
| insert/mapping/once/10000 | 570,475.856 | 14.1% |
| autocommit/mapping/once/20 | 26,753.524 | 5.3% |
| scan/native/reuse/100 | 101.11507 | 3.3% |
| scan/native/reuse/1000 | 421.82928 | 3.5% |
| scan/native/reuse/100000 | 38,724.536 | 4.2% |
| wide/native/reuse | 1,509.81316 | 3.2% |
| miss/native/reuse | 41.26488 | 1.4% |
| hit/native/reuse | 38.63391 | 3.1% |
| insert/native/reuse/1 | 1,458.68225 | 8.7% |
| insert/native/reuse/100 | 10,805.188 | 1.6% |
| insert/native/reuse/1000 | 47,966.478 | 36.5% |
| insert/native/reuse/10000 | 489,158.555 | 2.2% |
| autocommit/native/reuse/20 | 23,777.282 | 4.9% |
| generated/native/reuse/100 | 5,467.176 | 11.6% |
| update/native/reuse/1 | 1,766.34865 | 23.9% |
| erase/native/reuse/1 | 1,508.4641 | 14.1% |
| update/native/reuse/100 | 8,628.84867 | 18.4% |
| erase/native/reuse/100 | 5,471.53833 | 17.8% |
| scan/driver/reuse/100 | 114.49788 | 18.0% |
| scan/driver/reuse/1000 | 429.34324 | 25.7% |
| scan/driver/reuse/100000 | 41,352.515 | 4.5% |
| wide/driver/reuse | 1,641.32622 | 0.9% |
| miss/driver/reuse | 39.55532 | 3.6% |
| hit/driver/reuse | 40.76939 | 5.6% |
| insert/driver/reuse/1 | 1,281.3376 | 11.5% |
| insert/driver/reuse/100 | 11,570.28433 | 5.2% |
| insert/driver/reuse/1000 | 91,656.326 | 3.3% |
| insert/driver/reuse/10000 | 488,150.796 | 21.4% |
| autocommit/driver/reuse/20 | 25,469.944 | 44.1% |
| generated/driver/reuse/100 | 5,771.72367 | 18.0% |
| update/driver/reuse/1 | 1,383.05825 | 4.0% |
| erase/driver/reuse/1 | 1,411.88825 | 6.7% |
| update/driver/reuse/100 | 7,282.563 | 10.5% |
| erase/driver/reuse/100 | 6,054.35867 | 45.2% |
| scan/mapping/reuse/100 | 107.53767 | 7.2% |
| scan/mapping/reuse/1000 | 456.23933 | 2.8% |
| scan/mapping/reuse/100000 | 39,540.934 | 1.3% |
| wide/mapping/reuse | 2,095.04471 | 19.2% |
| miss/mapping/reuse | 49.87764 | 20.1% |
| hit/mapping/reuse | 43.59388 | 27.1% |
| insert/mapping/reuse/1 | 1,314.42555 | 14.8% |
| insert/mapping/reuse/100 | 5,586.06267 | 9.2% |
| insert/mapping/reuse/1000 | 61,056.963 | 16.7% |
| insert/mapping/reuse/10000 | 433,937.031 | 0.6% |
| autocommit/mapping/reuse/20 | 24,051.138 | 3.8% |
| scan/api/once/100 | 112.24734 | 3.8% |
| scan/api/once/1000 | 455.8018 | 1.8% |
| scan/api/once/100000 | 39,181.665 | 1.7% |
| miss/api/once | 68.91867 | 4.3% |
| hit/api/once | 71.11588 | 7.1% |
| insert/api/once/1 | 1,429.92635 | 14.4% |
| insert/api/once/100 | 7,947.84633 | 1.9% |
| insert/api/once/1000 | 66,687.823 | 4.6% |
| insert/api/once/10000 | 659,750.521 | 3.5% |
| autocommit/api/once/20 | 26,069.642 | 20.6% |
| generated/api/once/100 | 7,951.98733 | 40.3% |
| update/api/once/1 | 1,527.74755 | 6.6% |
| erase/api/once/1 | 1,348.9697 | 1.9% |
| update/api/once/100 | 8,373.09567 | 9.4% |
| erase/api/once/100 | 8,097.216 | 6.3% |
| miss/api/reuse | 51.28854 | 7.2% |
| hit/api/reuse | 46.20729 | 4.9% |
| insert/api/reuse/1 | 1,357.1875 | 4.7% |
| insert/api/reuse/100 | 6,266.26667 | 8.3% |
| insert/api/reuse/1000 | 48,388.614 | 5.6% |
| insert/api/reuse/10000 | 487,858.918 | 1.1% |
| autocommit/api/reuse/20 | 25,958.842 | 8.1% |
| generated/api/reuse/100 | 6,039.23033 | 5.3% |
| update/api/reuse/1 | 1,364.48385 | 2.8% |
| erase/api/reuse/1 | 1,301.0063 | 2.0% |
| update/api/reuse/100 | 6,037.146 | 41.7% |
| erase/api/reuse/100 | 5,609.435 | 9.5% |
| application/native/1 | 161.69466 | 3.3% |
| application/api/1 | 163.08271 | 3.5% |
| application/native/1000 | 927.00035 | 13.7% |
| application/api/1000 | 984.56719 | 3.9% |
| application/native/100000 | 79,405.566 | 1.3% |
| application/api/100000 | 81,859.984 | 6.9% |
| projection/owning/integers/1 | 75.41866 | 4.2% |
| projection/batch/integers/1 | 76.09363 | 3.1% |
| projection/owning/text/1 | 73.4332 | 2.3% |
| projection/batch/text/1 | 80.10229 | 11.5% |
| projection/owning/integers/1000 | 371.52683 | 2.2% |
| projection/batch/integers/1000 | 328.22925 | 2.0% |
| projection/owning/text/1000 | 476.75867 | 2.7% |
| projection/batch/text/1000 | 436.29902 | 2.5% |
| projection/owning/integers/100000 | 31,772.67 | 2.7% |
| projection/batch/integers/100000 | 25,924.393 | 2.7% |
| projection/owning/text/100000 | 43,049.034 | 5.4% |
| projection/batch/text/100000 | 37,082.189 | 0.8% |
| projection/fields/2 | 6.26553 | 1.7% |
| projection/slots/2 | 6.18422 | 6.3% |
| projection/fields/8 | 33.04125 | 0.9% |
| projection/slots/8 | 24.73386 | 1.2% |
| projection/fields/16 | 82.98623 | 2.4% |
| projection/slots/16 | 48.83211 | 4.9% |
| projection/fields/32 | 280.96569 | 5.6% |
| projection/slots/32 | 100.1049 | 3.9% |
| query/typed | 447.98255 | 1.2% |
| query/dynamic | 461.39591 | 8.7% |
| query/scalar | 234.65568 | 1.9% |
| query/tuple | 422.87361 | 2.1% |
| query/named | 438.76238 | 5.3% |
| query/runtime | 459.756 | 2.3% |
| query/inner | 525.36425 | 3.1% |
| query/left | 612.735 | 25.4% |
| query/grouped | 8,911.059 | 1.6% |
| query/in/1 | 66.28722 | 6.1% |
| query/in/16 | 83.36545 | 3.5% |
| query/in/256 | 309.63609 | 5.5% |
| stream/all | 23,908.601 | 6.3% |
| stream/first | 29,062.108 | 1.2% |
| schema/single | 2,561.70464 | 2.6% |
| schema/multiple | 10,379.35133 | 2.9% |
| construct/typed | 0.01324 | 1.8% |
| construct/dynamic | 0.06975 | 2.2% |
| construct/resolve | 0.00148 | 1.3% |
| construct/projection | 0.01722 | 1.5% |
| construct/owned | 0.01467 | 19.0% |
| construct/in/1 | 0.03028 | 19.6% |
| construct/in/16 | 0.03606 | 17.4% |
| construct/in/256 | 0.20517 | 5.0% |
| construct/copy | 0.03876 | 0.6% |
| construct/move_pair | 0.00924 | 0.9% |
