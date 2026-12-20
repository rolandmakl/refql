# PostgreSQL measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Server

Server 170012, libpq 170012. Google Benchmark v1.9.1, 2026-12-20T12:33:01+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 8996 |
| eager | 31580 |
| stream | 9408 |
| first | 9388 |
| pipeline/api/sequential | 12528 |
| pipeline/api/pipelined | 12520 |
| pipeline/native/sequential | 12532 |
| pipeline/native/pipelined | 12448 |
| pipeline/api/count | 12436 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 110.876 | 3.4% |
| scan/native/once/1000 | 416.80897 | 1.4% |
| scan/native/once/100000 | 35,402.429 | 1.4% |
| wide/native/once | 1,491.26818 | 3.1% |
| miss/native/once | 61.12098 | 6.0% |
| hit/native/once | 63.92771 | 3.7% |
| insert/native/once/1 | 1,307.08795 | 4.2% |
| insert/native/once/100 | 7,365.43033 | 4.6% |
| insert/native/once/1000 | 65,633.919 | 4.2% |
| insert/native/once/10000 | 633,785.353 | 7.2% |
| autocommit/native/once/20 | 27,020.731 | 25.9% |
| generated/native/once/100 | 13,172.47667 | 0.8% |
| update/native/once/1 | 1,602.93425 | 3.1% |
| erase/native/once/1 | 1,580.12695 | 4.8% |
| update/native/once/100 | 13,254.40833 | 2.2% |
| erase/native/once/100 | 13,091.214 | 3.6% |
| scan/driver/once/100 | 178.49063 | 5.3% |
| scan/driver/once/1000 | 478.43545 | 7.0% |
| scan/driver/once/100000 | 38,300.767 | 1.3% |
| wide/driver/once | 1,481.36989 | 2.6% |
| miss/driver/once | 66.02433 | 10.2% |
| hit/driver/once | 70.37839 | 9.6% |
| insert/driver/once/1 | 1,338.27105 | 21.8% |
| insert/driver/once/100 | 7,450.14467 | 6.8% |
| insert/driver/once/1000 | 63,531.902 | 1.5% |
| insert/driver/once/10000 | 623,960.119 | 2.8% |
| autocommit/driver/once/20 | 23,687.563 | 3.4% |
| generated/driver/once/100 | 8,226.20933 | 6.6% |
| update/driver/once/1 | 1,299.98905 | 2.1% |
| erase/driver/once/1 | 1,323.43265 | 3.3% |
| update/driver/once/100 | 8,327.911 | 5.6% |
| erase/driver/once/100 | 7,803.893 | 8.2% |
| scan/mapping/once/100 | 122.51437 | 5.2% |
| scan/mapping/once/1000 | 466.34645 | 0.8% |
| scan/mapping/once/100000 | 41,398.256 | 4.2% |
| wide/mapping/once | 1,652.12257 | 6.6% |
| miss/mapping/once | 71.8887 | 6.3% |
| hit/mapping/once | 75.54331 | 18.3% |
| insert/mapping/once/1 | 1,318.61725 | 6.0% |
| insert/mapping/once/100 | 7,608.375 | 14.5% |
| insert/mapping/once/1000 | 60,886.233 | 2.6% |
| insert/mapping/once/10000 | 616,821.317 | 2.6% |
| autocommit/mapping/once/20 | 33,206.64 | 11.9% |
| scan/native/reuse/100 | 111.56331 | 9.0% |
| scan/native/reuse/1000 | 402.22309 | 7.6% |
| scan/native/reuse/100000 | 36,755.361 | 5.2% |
| wide/native/reuse | 1,448.53875 | 5.5% |
| miss/native/reuse | 45.44684 | 1.7% |
| hit/native/reuse | 52.99344 | 10.4% |
| insert/native/reuse/1 | 1,526.0325 | 20.8% |
| insert/native/reuse/100 | 6,327.63067 | 9.4% |
| insert/native/reuse/1000 | 46,313.951 | 11.3% |
| insert/native/reuse/10000 | 437,073.774 | 5.0% |
| autocommit/native/reuse/20 | 22,005.545 | 0.9% |
| generated/native/reuse/100 | 5,930.11567 | 18.9% |
| update/native/reuse/1 | 1,326.3547 | 4.2% |
| erase/native/reuse/1 | 1,323.0025 | 3.4% |
| update/native/reuse/100 | 6,664.054 | 10.3% |
| erase/native/reuse/100 | 5,695.71267 | 10.7% |
| scan/driver/reuse/100 | 103.82528 | 6.3% |
| scan/driver/reuse/1000 | 430.97563 | 2.7% |
| scan/driver/reuse/100000 | 39,834.547 | 0.5% |
| wide/driver/reuse | 1,442.81916 | 3.6% |
| miss/driver/reuse | 45.25934 | 2.7% |
| hit/driver/reuse | 45.14888 | 2.2% |
| insert/driver/reuse/1 | 1,380.20435 | 5.9% |
| insert/driver/reuse/100 | 6,451.44867 | 11.5% |
| insert/driver/reuse/1000 | 50,772.109 | 10.9% |
| insert/driver/reuse/10000 | 536,954.248 | 1.4% |
| autocommit/driver/reuse/20 | 36,372.914 | 17.6% |
| generated/driver/reuse/100 | 6,049.09867 | 11.0% |
| update/driver/reuse/1 | 1,400.47565 | 5.4% |
| erase/driver/reuse/1 | 1,275.89435 | 20.3% |
| update/driver/reuse/100 | 6,086.221 | 5.5% |
| erase/driver/reuse/100 | 5,408.88667 | 4.5% |
| scan/mapping/reuse/100 | 110.97533 | 7.4% |
| scan/mapping/reuse/1000 | 466.17829 | 1.1% |
| scan/mapping/reuse/100000 | 43,031.029 | 7.1% |
| wide/mapping/reuse | 1,725.99735 | 2.3% |
| miss/mapping/reuse | 44.39568 | 3.6% |
| hit/mapping/reuse | 42.80912 | 2.0% |
| insert/mapping/reuse/1 | 1,623.7184 | 3.7% |
| insert/mapping/reuse/100 | 10,787.43233 | 7.2% |
| insert/mapping/reuse/1000 | 56,251.848 | 37.8% |
| insert/mapping/reuse/10000 | 496,039.653 | 4.0% |
| autocommit/mapping/reuse/20 | 22,797.42 | 3.0% |
| scan/api/once/100 | 122.42477 | 33.2% |
| scan/api/once/1000 | 453.608 | 1.7% |
| scan/api/once/100000 | 40,798.943 | 2.9% |
| miss/api/once | 56.99165 | 4.8% |
| hit/api/once | 58.94299 | 9.8% |
| insert/api/once/1 | 1,314.4843 | 5.1% |
| insert/api/once/100 | 7,276.66233 | 6.5% |
| insert/api/once/1000 | 92,407.026 | 18.7% |
| insert/api/once/10000 | 661,372.343 | 2.4% |
| autocommit/api/once/20 | 28,765.781 | 6.3% |
| generated/api/once/100 | 8,442.12167 | 3.4% |
| update/api/once/1 | 1,376.6147 | 15.5% |
| erase/api/once/1 | 1,392.24005 | 8.0% |
| update/api/once/100 | 9,362.07633 | 15.6% |
| erase/api/once/100 | 8,179.30467 | 4.5% |
| miss/api/reuse | 45.86853 | 3.0% |
| hit/api/reuse | 49.50125 | 4.5% |
| insert/api/reuse/1 | 1,331.03955 | 0.9% |
| insert/api/reuse/100 | 5,631.39833 | 18.0% |
| insert/api/reuse/1000 | 48,932.987 | 4.9% |
| insert/api/reuse/10000 | 451,995.029 | 5.2% |
| autocommit/api/reuse/20 | 23,342.942 | 1.9% |
| generated/api/reuse/100 | 6,362.99 | 9.4% |
| update/api/reuse/1 | 1,317.0913 | 16.3% |
| erase/api/reuse/1 | 1,327.90585 | 1.3% |
| update/api/reuse/100 | 6,563.662 | 4.7% |
| erase/api/reuse/100 | 6,032.83467 | 8.7% |
| bulk/once/100 | 1,657.19033 | 8.6% |
| bulk/reuse/100 | 1,604.409 | 5.8% |
| bulk/count/100 | 1,941.28233 | 11.3% |
| bulk/generated/once/100 | 6,927.71933 | 9.7% |
| bulk/generated/count/100 | 1,679.43433 | 6.0% |
| bulk/once/1000 | 4,909.091 | 14.9% |
| bulk/reuse/1000 | 7,164.541 | 109.3% |
| bulk/count/1000 | 5,825.197 | 19.5% |
| bulk/generated/once/1000 | 62,350.712 | 19.5% |
| bulk/generated/count/1000 | 4,695.653 | 14.1% |
| bulk/once/10000 | 28,896.88 | 5.9% |
| bulk/reuse/10000 | 29,309.504 | 9.5% |
| bulk/count/10000 | 26,651.468 | 5.9% |
| bulk/generated/once/10000 | 472,719.787 | 3.6% |
| bulk/generated/count/10000 | 24,506.549 | 1.9% |
| scan/decoder/reuse/100 | 102.64919 | 7.6% |
| scan/decoder/reuse/1000 | 464.10624 | 7.1% |
| scan/decoder/reuse/100000 | 39,733.635 | 2.5% |
| wide/decoder/reuse | 1,557.17944 | 0.9% |
| application/native/1 | 184.66663 | 14.4% |
| application/api/1 | 170.78339 | 14.7% |
| application/native/1000 | 913.101 | 6.5% |
| application/api/1000 | 910.09761 | 2.8% |
| application/native/100000 | 83,742.049 | 7.5% |
| application/api/100000 | 92,780.178 | 5.0% |
| projection/owning/integers/1 | 111.2231 | 13.4% |
| projection/batch/integers/1 | 74.3175 | 4.0% |
| projection/owning/text/1 | 89.30884 | 2.8% |
| projection/batch/text/1 | 95.00663 | 9.5% |
| projection/owning/integers/1000 | 366.93811 | 2.0% |
| projection/batch/integers/1000 | 345.4008 | 4.9% |
| projection/owning/text/1000 | 433.30564 | 7.1% |
| projection/batch/text/1000 | 444.29588 | 4.2% |
| projection/owning/integers/100000 | 32,789.35 | 0.2% |
| projection/batch/integers/100000 | 26,329.357 | 5.3% |
| projection/owning/text/100000 | 43,358.478 | 1.6% |
| projection/batch/text/100000 | 38,006.54 | 4.0% |
| projection/fields/2 | 6.14115 | 3.3% |
| projection/slots/2 | 6.23711 | 3.1% |
| projection/fields/8 | 34.65738 | 1.6% |
| projection/slots/8 | 23.94227 | 3.8% |
| projection/fields/16 | 117.63273 | 5.5% |
| projection/slots/16 | 49.71733 | 1.9% |
| projection/fields/32 | 302.72967 | 2.4% |
| projection/slots/32 | 99.52163 | 3.7% |
| query/typed | 443.99369 | 3.1% |
| query/dynamic | 448.52707 | 4.0% |
| query/scalar | 259.99566 | 8.3% |
| query/tuple | 407.31052 | 5.7% |
| query/named | 418.5992 | 3.4% |
| query/runtime | 445.5026 | 3.3% |
| query/inner | 507.56712 | 1.6% |
| query/left | 504.17092 | 1.1% |
| query/grouped | 8,988.44767 | 3.7% |
| query/in/1 | 69.06406 | 4.3% |
| query/in/16 | 95.91894 | 3.8% |
| query/in/256 | 313.06264 | 18.5% |
| stream/all | 25,618.728 | 3.7% |
| stream/first | 26,487.099 | 6.3% |
| schema/single | 2,512.821 | 5.5% |
| schema/multiple | 10,835.5905 | 6.9% |
| select/typed/once/1 | 94.03439 | 11.5% |
| select/typed/reuse/1 | 59.63649 | 14.5% |
| select/dynamic/once/1 | 85.15778 | 7.1% |
| select/dynamic/reuse/1 | 65.99224 | 5.0% |
| select/typed/once/20 | 114.3996 | 6.6% |
| select/typed/reuse/20 | 147.10001 | 14.2% |
| select/dynamic/once/20 | 128.97543 | 32.6% |
| select/dynamic/reuse/20 | 118.27173 | 7.8% |
| select/typed/once/1000 | 1,293.30482 | 1.5% |
| select/typed/reuse/1000 | 1,313.16677 | 18.9% |
| select/dynamic/once/1000 | 1,259.06386 | 14.2% |
| select/dynamic/reuse/1000 | 1,253.34918 | 8.2% |
| select/batch/once/20 | 103.38663 | 0.4% |
| select/batch/reuse/20 | 95.72679 | 4.7% |
| select/stream/once/20 | 112.65447 | 6.1% |
| select/stream/reuse/20 | 96.48916 | 10.6% |
| select/prepare_close | 139.97792 | 11.4% |
| pipeline/native/sequential/100 | 6,723.004 | 50.6% |
| pipeline/native/pipelined/100 | 2,169.231 | 10.9% |
| pipeline/api/sequential/100 | 5,492.627 | 25.0% |
| pipeline/api/pipelined/100 | 1,799.292 | 13.8% |
| pipeline/api/once/100 | 2,152.074 | 5.5% |
| pipeline/api/count/100 | 1,610.458 | 8.4% |
| pipeline/native/sequential/1000 | 48,091.259 | 4.5% |
| pipeline/native/pipelined/1000 | 6,587.25 | 9.4% |
| pipeline/api/sequential/1000 | 45,750.16 | 7.7% |
| pipeline/api/pipelined/1000 | 8,225.598 | 3.5% |
| pipeline/api/once/1000 | 14,443.004 | 23.3% |
| pipeline/api/count/1000 | 4,028.325 | 3.5% |
| pipeline/native/sequential/10000 | 463,847.21 | 3.9% |
| pipeline/native/pipelined/10000 | 55,991.311 | 2.4% |
| pipeline/api/sequential/10000 | 465,788.032 | 3.9% |
| pipeline/api/pipelined/10000 | 80,820.633 | 8.8% |
| pipeline/api/once/10000 | 62,100.24 | 2.4% |
| pipeline/api/count/10000 | 26,777.611 | 32.2% |
| pipeline/window/8/10000 | 127,243.125 | 11.3% |
| pipeline/window/16/10000 | 80,435.737 | 3.1% |
| pipeline/window/32/10000 | 65,791.649 | 6.5% |
| pipeline/window/64/10000 | 76,204.433 | 22.9% |
| pipeline/window/128/10000 | 52,345.537 | 6.8% |
| construct/typed | 0.01357 | 3.9% |
| construct/dynamic | 0.06891 | 0.6% |
| construct/resolve | 0.00151 | 0.1% |
| construct/projection | 0.01767 | 2.2% |
| construct/owned | 0.01426 | 3.2% |
| construct/in/1 | 0.02838 | 1.4% |
| construct/in/16 | 0.03284 | 2.0% |
| construct/in/256 | 0.1832 | 3.2% |
| construct/copy | 0.03493 | 1.9% |
| construct/move_pair | 0.00866 | 1.1% |
