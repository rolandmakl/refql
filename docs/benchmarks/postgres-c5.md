# PostgreSQL measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Server

Server 170012, libpq 170012. Google Benchmark v1.9.1, 2026-12-20T13:47:42+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 9100 |
| eager | 31604 |
| stream | 9244 |
| first | 9264 |
| pipeline/api/sequential | 12364 |
| pipeline/api/pipelined | 12508 |
| pipeline/native/sequential | 12492 |
| pipeline/native/pipelined | 12436 |
| pipeline/api/count | 12500 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 112.10148 | 3.7% |
| scan/native/once/1000 | 417.00434 | 3.0% |
| scan/native/once/100000 | 36,176.983 | 3.2% |
| wide/native/once | 1,443.50116 | 2.0% |
| miss/native/once | 56.87151 | 8.4% |
| hit/native/once | 59.14079 | 8.8% |
| insert/native/once/1 | 1,254.9279 | 8.4% |
| insert/native/once/100 | 7,156.18666 | 3.4% |
| insert/native/once/1000 | 63,772.988 | 14.5% |
| insert/native/once/10000 | 630,817.019 | 6.7% |
| autocommit/native/once/20 | 24,669.727 | 43.7% |
| generated/native/once/100 | 7,255.68267 | 7.5% |
| update/native/once/1 | 1,306.3196 | 20.2% |
| erase/native/once/1 | 1,798.07615 | 5.0% |
| update/native/once/100 | 12,990.725 | 5.0% |
| erase/native/once/100 | 11,806.36133 | 4.0% |
| scan/driver/once/100 | 189.78394 | 6.6% |
| scan/driver/once/1000 | 452.82547 | 6.2% |
| scan/driver/once/100000 | 38,894.491 | 2.6% |
| wide/driver/once | 1,525.75744 | 2.3% |
| miss/driver/once | 61.91238 | 6.3% |
| hit/driver/once | 69.13717 | 3.1% |
| insert/driver/once/1 | 1,284.4996 | 5.3% |
| insert/driver/once/100 | 7,057.232 | 15.1% |
| insert/driver/once/1000 | 62,325.24 | 4.2% |
| insert/driver/once/10000 | 659,535.281 | 7.3% |
| autocommit/driver/once/20 | 24,436.027 | 2.6% |
| generated/driver/once/100 | 7,380.69867 | 13.8% |
| update/driver/once/1 | 1,348.27195 | 0.6% |
| erase/driver/once/1 | 1,301.7306 | 5.6% |
| update/driver/once/100 | 7,496.86067 | 8.8% |
| erase/driver/once/100 | 7,272.26167 | 4.7% |
| scan/mapping/once/100 | 123.72788 | 3.6% |
| scan/mapping/once/1000 | 452.32317 | 4.1% |
| scan/mapping/once/100000 | 43,424.403 | 2.8% |
| wide/mapping/once | 1,757.745 | 2.3% |
| miss/mapping/once | 63.84712 | 13.4% |
| hit/mapping/once | 63.80455 | 6.3% |
| insert/mapping/once/1 | 1,405.7716 | 7.8% |
| insert/mapping/once/100 | 12,060.92633 | 4.6% |
| insert/mapping/once/1000 | 62,034.379 | 31.0% |
| insert/mapping/once/10000 | 606,924.612 | 6.0% |
| autocommit/mapping/once/20 | 23,614.95799 | 1.7% |
| scan/native/reuse/100 | 95.64442 | 5.3% |
| scan/native/reuse/1000 | 401.81003 | 1.4% |
| scan/native/reuse/100000 | 38,389.443 | 2.4% |
| wide/native/reuse | 2,134.8654 | 13.9% |
| miss/native/reuse | 42.93288 | 29.5% |
| hit/native/reuse | 42.85547 | 15.8% |
| insert/native/reuse/1 | 1,388.4193 | 9.9% |
| insert/native/reuse/100 | 7,259.98 | 5.1% |
| insert/native/reuse/1000 | 48,618.271 | 25.5% |
| insert/native/reuse/10000 | 465,007.257 | 3.7% |
| autocommit/native/reuse/20 | 23,050.957 | 2.9% |
| generated/native/reuse/100 | 6,132.33033 | 12.9% |
| update/native/reuse/1 | 1,272.4672 | 3.7% |
| erase/native/reuse/1 | 1,305.123 | 3.2% |
| update/native/reuse/100 | 6,360.97833 | 31.7% |
| erase/native/reuse/100 | 6,789.26167 | 24.3% |
| scan/driver/reuse/100 | 108.29636 | 2.7% |
| scan/driver/reuse/1000 | 424.17838 | 0.6% |
| scan/driver/reuse/100000 | 38,947.603 | 1.5% |
| wide/driver/reuse | 1,496.11579 | 1.8% |
| miss/driver/reuse | 42.83978 | 3.4% |
| hit/driver/reuse | 42.24612 | 3.6% |
| insert/driver/reuse/1 | 1,262.35325 | 2.1% |
| insert/driver/reuse/100 | 6,579.023 | 8.2% |
| insert/driver/reuse/1000 | 50,289.467 | 17.8% |
| insert/driver/reuse/10000 | 470,661.086 | 3.2% |
| autocommit/driver/reuse/20 | 24,775.403 | 12.2% |
| generated/driver/reuse/100 | 6,004.29367 | 24.0% |
| update/driver/reuse/1 | 1,262.14395 | 9.1% |
| erase/driver/reuse/1 | 1,483.26445 | 25.2% |
| update/driver/reuse/100 | 11,157.29133 | 6.7% |
| erase/driver/reuse/100 | 10,118.59267 | 4.6% |
| scan/mapping/reuse/100 | 157.73914 | 4.0% |
| scan/mapping/reuse/1000 | 515.4196 | 8.6% |
| scan/mapping/reuse/100000 | 41,312.556 | 2.9% |
| wide/mapping/reuse | 1,591.65153 | 3.9% |
| miss/mapping/reuse | 45.71535 | 3.8% |
| hit/mapping/reuse | 45.90328 | 7.4% |
| insert/mapping/reuse/1 | 1,426.9786 | 21.4% |
| insert/mapping/reuse/100 | 5,402.83267 | 2.5% |
| insert/mapping/reuse/1000 | 46,126.746 | 4.5% |
| insert/mapping/reuse/10000 | 460,710.531 | 6.5% |
| autocommit/mapping/reuse/20 | 22,221.197 | 2.1% |
| scan/api/once/100 | 123.93816 | 10.6% |
| scan/api/once/1000 | 439.90535 | 3.5% |
| scan/api/once/100000 | 40,063.44 | 4.4% |
| miss/api/once | 60.05366 | 2.4% |
| hit/api/once | 67.05774 | 8.6% |
| insert/api/once/1 | 1,664.6655 | 17.2% |
| insert/api/once/100 | 7,829.86467 | 15.7% |
| insert/api/once/1000 | 60,545.868 | 25.2% |
| insert/api/once/10000 | 674,759.29 | 7.9% |
| autocommit/api/once/20 | 24,661.552 | 1.7% |
| generated/api/once/100 | 8,730.33367 | 9.1% |
| update/api/once/1 | 1,402.59835 | 4.4% |
| erase/api/once/1 | 1,348.0217 | 1.8% |
| update/api/once/100 | 9,210.83667 | 13.3% |
| erase/api/once/100 | 7,978.44267 | 11.9% |
| miss/api/reuse | 42.36807 | 3.1% |
| hit/api/reuse | 43.41824 | 5.5% |
| insert/api/reuse/1 | 1,328.77535 | 6.3% |
| insert/api/reuse/100 | 5,932.25267 | 7.5% |
| insert/api/reuse/1000 | 49,190.439 | 27.0% |
| insert/api/reuse/10000 | 530,326.397 | 7.3% |
| autocommit/api/reuse/20 | 21,893.383 | 3.9% |
| generated/api/reuse/100 | 5,890.968 | 16.2% |
| update/api/reuse/1 | 1,624.81035 | 10.9% |
| erase/api/reuse/1 | 1,570.6312 | 5.2% |
| update/api/reuse/100 | 10,771.325 | 13.6% |
| erase/api/reuse/100 | 10,315.26067 | 13.4% |
| bulk/once/100 | 1,818.40033 | 14.9% |
| bulk/reuse/100 | 1,547.92 | 20.8% |
| bulk/count/100 | 1,687.906 | 8.3% |
| bulk/generated/once/100 | 6,188.431 | 6.8% |
| bulk/generated/count/100 | 1,994.09733 | 27.8% |
| bulk/once/1000 | 4,564.748 | 24.1% |
| bulk/reuse/1000 | 5,145.164 | 116.2% |
| bulk/count/1000 | 4,396.157 | 4.8% |
| bulk/generated/once/1000 | 48,980.339 | 1.4% |
| bulk/generated/count/1000 | 4,451.752 | 25.9% |
| bulk/once/10000 | 27,722.304 | 2.0% |
| bulk/reuse/10000 | 29,463.632 | 8.9% |
| bulk/count/10000 | 26,121.21 | 3.8% |
| bulk/generated/once/10000 | 436,990.264 | 2.8% |
| bulk/generated/count/10000 | 24,681.214 | 3.3% |
| scan/decoder/reuse/100 | 103.79565 | 9.1% |
| scan/decoder/reuse/1000 | 435.80057 | 1.1% |
| scan/decoder/reuse/100000 | 42,850.614 | 10.0% |
| wide/decoder/reuse | 1,826.579 | 12.0% |
| application/native/1 | 150.58003 | 22.2% |
| application/api/1 | 222.8976 | 26.3% |
| application/native/1000 | 1,136.54081 | 7.0% |
| application/api/1000 | 1,029.83073 | 3.3% |
| application/native/100000 | 81,198.663 | 4.5% |
| application/api/100000 | 83,265.484 | 2.5% |
| projection/owning/integers/1 | 75.10028 | 6.8% |
| projection/batch/integers/1 | 85.25832 | 3.1% |
| projection/owning/text/1 | 77.70003 | 4.8% |
| projection/batch/text/1 | 81.15128 | 4.8% |
| projection/owning/integers/1000 | 431.64184 | 23.7% |
| projection/batch/integers/1000 | 352.20327 | 2.9% |
| projection/owning/text/1000 | 462.43761 | 0.9% |
| projection/batch/text/1000 | 429.87857 | 2.9% |
| projection/owning/integers/100000 | 32,666.22 | 0.4% |
| projection/batch/integers/100000 | 27,619.596 | 1.6% |
| projection/owning/text/100000 | 45,175.84 | 2.0% |
| projection/batch/text/100000 | 37,612.888 | 7.0% |
| projection/fields/2 | 7.42183 | 14.1% |
| projection/slots/2 | 6.65419 | 2.3% |
| projection/fields/8 | 36.8956 | 2.6% |
| projection/slots/8 | 25.79473 | 1.8% |
| projection/fields/16 | 139.46187 | 13.6% |
| projection/slots/16 | 51.71392 | 2.4% |
| projection/fields/32 | 313.11263 | 12.5% |
| projection/slots/32 | 111.29657 | 11.8% |
| query/typed | 498.89483 | 3.6% |
| query/dynamic | 474.99053 | 6.2% |
| query/scalar | 270.85128 | 10.5% |
| query/tuple | 515.91337 | 20.8% |
| query/named | 524.68967 | 10.1% |
| query/runtime | 452.72656 | 1.1% |
| query/inner | 573.84291 | 3.5% |
| query/left | 614.7099 | 12.0% |
| query/grouped | 9,926.546 | 2.9% |
| query/in/1 | 67.59245 | 10.1% |
| query/in/16 | 86.35017 | 19.7% |
| query/in/256 | 338.0489 | 6.9% |
| stream/all | 33,398.533 | 9.0% |
| stream/first | 33,627.818 | 8.1% |
| schema/single | 3,075.6375 | 11.8% |
| schema/multiple | 11,297.1095 | 6.8% |
| select/typed/once/1 | 90.30376 | 16.6% |
| select/typed/reuse/1 | 74.95434 | 2.6% |
| select/dynamic/once/1 | 118.24406 | 8.9% |
| select/dynamic/reuse/1 | 88.88849 | 37.8% |
| select/typed/once/20 | 123.65722 | 7.1% |
| select/typed/reuse/20 | 98.56341 | 4.6% |
| select/dynamic/once/20 | 118.1097 | 3.5% |
| select/dynamic/reuse/20 | 94.26243 | 3.1% |
| select/typed/once/1000 | 1,279.30032 | 1.3% |
| select/typed/reuse/1000 | 1,269.87135 | 6.3% |
| select/dynamic/once/1000 | 1,377.323 | 39.1% |
| select/dynamic/reuse/1000 | 1,292.8646 | 3.2% |
| select/batch/once/20 | 116.60448 | 29.2% |
| select/batch/reuse/20 | 105.7029 | 5.2% |
| select/stream/once/20 | 114.14125 | 4.8% |
| select/stream/reuse/20 | 93.30129 | 11.3% |
| select/prepare_close | 116.00629 | 6.7% |
| pipeline/native/sequential/100 | 5,363.456 | 19.5% |
| pipeline/native/pipelined/100 | 1,972.816 | 102.0% |
| pipeline/api/sequential/100 | 5,753.639 | 14.6% |
| pipeline/api/pipelined/100 | 1,878.528 | 3.9% |
| pipeline/api/prepared_set/100 | 2,049.669 | 21.2% |
| pipeline/api/once/100 | 2,153.786 | 14.2% |
| pipeline/api/once_set/100 | 2,285.532 | 16.9% |
| pipeline/api/count/100 | 1,900.319 | 13.2% |
| pipeline/native/sequential/1000 | 54,523.521 | 4.3% |
| pipeline/native/pipelined/1000 | 7,060.32 | 14.2% |
| pipeline/api/sequential/1000 | 47,200.722 | 3.8% |
| pipeline/api/pipelined/1000 | 7,404.663 | 17.4% |
| pipeline/api/prepared_set/1000 | 7,819.939 | 26.1% |
| pipeline/api/once/1000 | 7,838.22 | 4.4% |
| pipeline/api/once_set/1000 | 8,146.98 | 14.7% |
| pipeline/api/count/1000 | 4,367.156 | 29.8% |
| pipeline/native/sequential/10000 | 468,454.754 | 3.8% |
| pipeline/native/pipelined/10000 | 59,535.301 | 16.4% |
| pipeline/api/sequential/10000 | 512,111.17 | 2.1% |
| pipeline/api/pipelined/10000 | 55,584.024 | 6.4% |
| pipeline/api/prepared_set/10000 | 61,602.467 | 6.9% |
| pipeline/api/once/10000 | 58,491.973 | 17.7% |
| pipeline/api/once_set/10000 | 61,514.694 | 23.8% |
| pipeline/api/count/10000 | 22,554.798 | 47.8% |
| pipeline/window/8/10000 | 113,040.083 | 4.5% |
| pipeline/window/16/10000 | 80,479.99 | 3.0% |
| pipeline/window/32/10000 | 65,347.297 | 6.2% |
| pipeline/window/64/10000 | 63,596.894 | 22.4% |
| pipeline/window/128/10000 | 54,016.261 | 5.5% |
| construct/typed | 0.01293 | 2.2% |
| construct/dynamic | 0.0669 | 3.6% |
| construct/resolve | 0.00148 | 0.9% |
| construct/projection | 0.01775 | 1.4% |
| construct/owned | 0.01458 | 7.8% |
| construct/in/1 | 0.02867 | 1.6% |
| construct/in/16 | 0.03303 | 0.9% |
| construct/in/256 | 0.18491 | 0.8% |
| construct/copy | 0.03943 | 14.1% |
| construct/move_pair | 0.00958 | 4.4% |
