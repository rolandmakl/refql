# PostgreSQL measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Server

Server 170012, libpq 170012. Google Benchmark v1.9.1, 2026-12-20T11:56:12+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 9060 |
| eager | 31456 |
| stream | 9280 |
| first | 9164 |
| pipeline/api/sequential | 12396 |
| pipeline/api/pipelined | 12420 |
| pipeline/native/sequential | 12508 |
| pipeline/native/pipelined | 12404 |
| pipeline/api/count | 12336 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 113.61694 | 10.7% |
| scan/native/once/1000 | 411.83203 | 1.2% |
| scan/native/once/100000 | 38,931.201 | 5.2% |
| wide/native/once | 1,461.73811 | 0.2% |
| miss/native/once | 65.70397 | 2.5% |
| hit/native/once | 64.54231 | 5.7% |
| insert/native/once/1 | 1,312.80495 | 1.8% |
| insert/native/once/100 | 7,169.81267 | 11.8% |
| insert/native/once/1000 | 67,902.757 | 1.8% |
| insert/native/once/10000 | 690,235.67 | 13.1% |
| autocommit/native/once/20 | 22,693.462 | 1.5% |
| generated/native/once/100 | 7,276.56933 | 15.7% |
| update/native/once/1 | 1,378.97415 | 11.0% |
| erase/native/once/1 | 1,390.22445 | 20.4% |
| update/native/once/100 | 7,640.556 | 5.7% |
| erase/native/once/100 | 6,770.08067 | 17.3% |
| scan/driver/once/100 | 111.32058 | 8.0% |
| scan/driver/once/1000 | 445.82258 | 1.1% |
| scan/driver/once/100000 | 38,957.149 | 2.1% |
| wide/driver/once | 1,568.23506 | 3.6% |
| miss/driver/once | 70.81672 | 8.4% |
| hit/driver/once | 64.57036 | 8.1% |
| insert/driver/once/1 | 1,366.762 | 8.0% |
| insert/driver/once/100 | 6,932.9 | 6.8% |
| insert/driver/once/1000 | 62,871.416 | 3.9% |
| insert/driver/once/10000 | 657,059.852 | 7.8% |
| autocommit/driver/once/20 | 23,469.525 | 4.3% |
| generated/driver/once/100 | 8,645.29033 | 9.3% |
| update/driver/once/1 | 1,567.6873 | 13.3% |
| erase/driver/once/1 | 1,340.3801 | 5.4% |
| update/driver/once/100 | 7,982.94267 | 26.1% |
| erase/driver/once/100 | 7,454.19033 | 6.5% |
| scan/mapping/once/100 | 114.54693 | 3.9% |
| scan/mapping/once/1000 | 464.61303 | 1.3% |
| scan/mapping/once/100000 | 41,118.138 | 1.4% |
| wide/mapping/once | 1,625.62247 | 1.5% |
| miss/mapping/once | 63.06396 | 5.0% |
| hit/mapping/once | 63.45895 | 7.5% |
| insert/mapping/once/1 | 1,278.155 | 17.1% |
| insert/mapping/once/100 | 7,431.65233 | 7.8% |
| insert/mapping/once/1000 | 60,954.953 | 2.1% |
| insert/mapping/once/10000 | 619,242.506 | 0.8% |
| autocommit/mapping/once/20 | 24,393.363 | 32.6% |
| scan/native/reuse/100 | 101.98828 | 7.2% |
| scan/native/reuse/1000 | 409.18097 | 3.1% |
| scan/native/reuse/100000 | 35,500.135 | 6.7% |
| wide/native/reuse | 1,379.64258 | 3.7% |
| miss/native/reuse | 46.51816 | 49.8% |
| hit/native/reuse | 54.14302 | 17.1% |
| insert/native/reuse/1 | 1,417.40305 | 41.2% |
| insert/native/reuse/100 | 5,835.863 | 23.3% |
| insert/native/reuse/1000 | 46,702.529 | 16.7% |
| insert/native/reuse/10000 | 463,247.988 | 1.7% |
| autocommit/native/reuse/20 | 23,808.155 | 5.1% |
| generated/native/reuse/100 | 6,216.48567 | 11.2% |
| update/native/reuse/1 | 1,255.63955 | 0.4% |
| erase/native/reuse/1 | 1,248.3159 | 5.1% |
| update/native/reuse/100 | 5,770.81067 | 9.5% |
| erase/native/reuse/100 | 6,032.546 | 11.1% |
| scan/driver/reuse/100 | 113.25252 | 5.7% |
| scan/driver/reuse/1000 | 425.07742 | 2.1% |
| scan/driver/reuse/100000 | 38,778.752 | 2.3% |
| wide/driver/reuse | 1,489.44235 | 0.8% |
| miss/driver/reuse | 40.02204 | 6.7% |
| hit/driver/reuse | 46.45765 | 3.2% |
| insert/driver/reuse/1 | 1,324.66075 | 17.0% |
| insert/driver/reuse/100 | 6,543.54667 | 11.8% |
| insert/driver/reuse/1000 | 52,220.748 | 12.0% |
| insert/driver/reuse/10000 | 475,267.207 | 3.7% |
| autocommit/driver/reuse/20 | 37,088.218 | 28.5% |
| generated/driver/reuse/100 | 5,386.082 | 11.0% |
| update/driver/reuse/1 | 1,288.8901 | 11.5% |
| erase/driver/reuse/1 | 1,261.55175 | 0.6% |
| update/driver/reuse/100 | 6,695.104 | 12.7% |
| erase/driver/reuse/100 | 5,754.37433 | 9.9% |
| scan/mapping/reuse/100 | 111.38073 | 4.5% |
| scan/mapping/reuse/1000 | 490.36057 | 6.4% |
| scan/mapping/reuse/100000 | 41,342.139 | 2.9% |
| wide/mapping/reuse | 1,619.57539 | 2.4% |
| miss/mapping/reuse | 49.00653 | 7.0% |
| hit/mapping/reuse | 50.64503 | 7.0% |
| insert/mapping/reuse/1 | 1,220.9921 | 3.7% |
| insert/mapping/reuse/100 | 6,133.16533 | 5.2% |
| insert/mapping/reuse/1000 | 46,416.054 | 5.9% |
| insert/mapping/reuse/10000 | 483,449.867 | 2.0% |
| autocommit/mapping/reuse/20 | 24,236.751 | 2.3% |
| scan/api/once/100 | 127.95812 | 9.3% |
| scan/api/once/1000 | 451.17488 | 3.9% |
| scan/api/once/100000 | 39,279.227 | 1.8% |
| miss/api/once | 73.71819 | 3.4% |
| hit/api/once | 66.34694 | 12.0% |
| insert/api/once/1 | 1,806.0895 | 9.9% |
| insert/api/once/100 | 8,052.64167 | 21.9% |
| insert/api/once/1000 | 60,864.968 | 25.3% |
| insert/api/once/10000 | 625,500.064 | 3.4% |
| autocommit/api/once/20 | 23,802.279 | 3.9% |
| generated/api/once/100 | 7,597.41133 | 12.3% |
| update/api/once/1 | 1,350.0861 | 9.0% |
| erase/api/once/1 | 1,774.6753 | 19.4% |
| update/api/once/100 | 8,319.912 | 43.4% |
| erase/api/once/100 | 12,488.13833 | 5.6% |
| miss/api/reuse | 83.59816 | 5.1% |
| hit/api/reuse | 86.47994 | 2.2% |
| insert/api/reuse/1 | 1,527.0672 | 20.1% |
| insert/api/reuse/100 | 11,410.322 | 25.8% |
| insert/api/reuse/1000 | 56,785.501 | 17.7% |
| insert/api/reuse/10000 | 488,931.13 | 0.4% |
| autocommit/api/reuse/20 | 23,973.051 | 40.4% |
| generated/api/reuse/100 | 6,126.71 | 11.5% |
| update/api/reuse/1 | 1,284.51165 | 2.9% |
| erase/api/reuse/1 | 1,319.74465 | 7.6% |
| update/api/reuse/100 | 6,423.21133 | 4.3% |
| erase/api/reuse/100 | 8,202.30233 | 20.0% |
| bulk/once/100 | 1,718.57567 | 6.0% |
| bulk/reuse/100 | 1,572.55067 | 11.1% |
| bulk/count/100 | 1,720.39867 | 4.0% |
| bulk/generated/once/100 | 6,253.87667 | 4.7% |
| bulk/generated/count/100 | 1,571.308 | 5.6% |
| bulk/once/1000 | 4,085.57 | 9.3% |
| bulk/reuse/1000 | 4,835.179 | 106.4% |
| bulk/count/1000 | 4,408.108 | 45.5% |
| bulk/generated/once/1000 | 47,716.736 | 8.5% |
| bulk/generated/count/1000 | 4,137.657 | 21.4% |
| bulk/once/10000 | 27,790.646 | 3.0% |
| bulk/reuse/10000 | 26,166.513 | 5.8% |
| bulk/count/10000 | 24,910.853 | 9.0% |
| bulk/generated/once/10000 | 493,989.833 | 3.8% |
| bulk/generated/count/10000 | 21,736.24 | 7.3% |
| scan/decoder/reuse/100 | 112.02189 | 5.2% |
| scan/decoder/reuse/1000 | 437.84854 | 3.4% |
| scan/decoder/reuse/100000 | 39,942.762 | 3.3% |
| wide/decoder/reuse | 1,575.65422 | 1.3% |
| application/native/1 | 171.65873 | 5.1% |
| application/api/1 | 190.14242 | 6.9% |
| application/native/1000 | 893.70555 | 4.9% |
| application/api/1000 | 952.16579 | 0.4% |
| application/native/100000 | 80,842.037 | 19.2% |
| application/api/100000 | 91,310.663 | 0.9% |
| projection/owning/integers/1 | 114.83505 | 27.2% |
| projection/batch/integers/1 | 75.73152 | 1.4% |
| projection/owning/text/1 | 71.19105 | 10.6% |
| projection/batch/text/1 | 77.26325 | 4.6% |
| projection/owning/integers/1000 | 338.79897 | 4.3% |
| projection/batch/integers/1000 | 316.45236 | 7.3% |
| projection/owning/text/1000 | 439.29618 | 0.8% |
| projection/batch/text/1000 | 447.23601 | 6.6% |
| projection/owning/integers/100000 | 31,014.542 | 0.7% |
| projection/batch/integers/100000 | 26,526.428 | 3.9% |
| projection/owning/text/100000 | 46,978.25 | 6.6% |
| projection/batch/text/100000 | 38,639.017 | 4.1% |
| projection/fields/2 | 6.47593 | 0.9% |
| projection/slots/2 | 6.4828 | 1.7% |
| projection/fields/8 | 36.61076 | 5.2% |
| projection/slots/8 | 27.17769 | 4.2% |
| projection/fields/16 | 114.25324 | 4.0% |
| projection/slots/16 | 50.47033 | 2.3% |
| projection/fields/32 | 302.72882 | 0.8% |
| projection/slots/32 | 98.68916 | 1.6% |
| query/typed | 456.41287 | 1.3% |
| query/dynamic | 450.97324 | 1.8% |
| query/scalar | 215.83587 | 1.9% |
| query/tuple | 403.09076 | 1.8% |
| query/named | 407.82523 | 6.6% |
| query/runtime | 415.61713 | 3.4% |
| query/inner | 498.83373 | 5.2% |
| query/left | 535.26852 | 2.3% |
| query/grouped | 9,144.72 | 7.1% |
| query/in/1 | 71.32816 | 16.7% |
| query/in/16 | 112.14078 | 23.3% |
| query/in/256 | 300.82801 | 1.2% |
| stream/all | 25,256.811 | 6.7% |
| stream/first | 27,865.836 | 6.0% |
| schema/single | 2,545.91422 | 10.6% |
| schema/multiple | 10,520.077 | 1.8% |
| select/typed/once/1 | 90.55626 | 8.3% |
| select/typed/reuse/1 | 68.01178 | 5.5% |
| select/dynamic/once/1 | 92.49415 | 12.6% |
| select/dynamic/reuse/1 | 83.77202 | 31.3% |
| select/typed/once/20 | 147.67501 | 21.6% |
| select/typed/reuse/20 | 105.1893 | 21.7% |
| select/dynamic/once/20 | 103.69163 | 9.8% |
| select/dynamic/reuse/20 | 87.40247 | 7.3% |
| select/typed/once/1000 | 1,401.29945 | 4.4% |
| select/typed/reuse/1000 | 1,460.17591 | 12.7% |
| select/dynamic/once/1000 | 1,258.31443 | 1.8% |
| select/dynamic/reuse/1000 | 1,253.49614 | 1.1% |
| select/batch/once/20 | 108.13765 | 4.0% |
| select/batch/reuse/20 | 91.76587 | 5.6% |
| select/stream/once/20 | 109.84065 | 2.9% |
| select/stream/reuse/20 | 91.092 | 2.2% |
| select/prepare_close | 128.8365 | 6.2% |
| pipeline/native/sequential/100 | 7,222.062 | 50.7% |
| pipeline/native/pipelined/100 | 2,518.439 | 50.9% |
| pipeline/api/sequential/100 | 6,567.613 | 26.8% |
| pipeline/api/pipelined/100 | 1,821.819 | 19.6% |
| pipeline/api/once/100 | 2,174.755 | 1.8% |
| pipeline/api/count/100 | 1,507.188 | 27.7% |
| pipeline/native/sequential/1000 | 49,000.148 | 9.8% |
| pipeline/native/pipelined/1000 | 7,560.563 | 11.6% |
| pipeline/api/sequential/1000 | 45,732.124 | 7.7% |
| pipeline/api/pipelined/1000 | 7,244.445 | 12.8% |
| pipeline/api/once/1000 | 7,482.922 | 14.8% |
| pipeline/api/count/1000 | 4,562.345 | 12.2% |
| pipeline/native/sequential/10000 | 464,639.187 | 5.8% |
| pipeline/native/pipelined/10000 | 55,752.42 | 2.6% |
| pipeline/api/sequential/10000 | 470,158.688 | 9.3% |
| pipeline/api/pipelined/10000 | 68,351.634 | 24.7% |
| pipeline/api/once/10000 | 63,578.176 | 26.4% |
| pipeline/api/count/10000 | 19,828.199 | 57.7% |
| pipeline/window/8/10000 | 108,200.1 | 8.1% |
| pipeline/window/16/10000 | 75,062.103 | 2.1% |
| pipeline/window/32/10000 | 66,678.442 | 4.4% |
| pipeline/window/64/10000 | 55,851.859 | 18.6% |
| pipeline/window/128/10000 | 51,142.372 | 5.5% |
| construct/typed | 0.01301 | 1.0% |
| construct/dynamic | 0.06766 | 1.3% |
| construct/resolve | 0.00152 | 0.7% |
| construct/projection | 0.0177 | 1.7% |
| construct/owned | 0.01426 | 3.8% |
| construct/in/1 | 0.02758 | 4.4% |
| construct/in/16 | 0.03276 | 0.7% |
| construct/in/256 | 0.18788 | 0.6% |
| construct/copy | 0.03604 | 1.5% |
| construct/move_pair | 0.00875 | 3.6% |
