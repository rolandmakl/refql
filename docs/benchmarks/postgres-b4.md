# PostgreSQL measurements

c++ (GCC) 16.2.0 on 12th Gen Intel(R) Core(TM) i5-12600K, Linux-5.15.90.1-microsoft-standard-WSL2-x86_64-with-glibc2.41.

See [methodology and limitations](../BENCHMARKS.md) for what each operation includes.

## Server

Server 170012, libpq 170012. Google Benchmark v1.9.1, 2026-12-20T14:29:31+00:00.

| Separate client process | Peak KiB |
| --- | --- |
| fixture | 9020 |
| eager | 31292 |
| stream | 9268 |
| first | 9236 |
| pipeline/api/sequential | 12440 |
| pipeline/api/pipelined | 12496 |
| pipeline/native/sequential | 12428 |
| pipeline/native/pipelined | 12332 |
| pipeline/api/count | 12280 |

Wall time per operation or complete batch. CV is the coefficient of variation across three runs.

| Workload | Median µs | CV |
| --- | --- | --- |
| scan/native/once/100 | 148.02367 | 10.9% |
| scan/native/once/1000 | 451.11961 | 6.4% |
| scan/native/once/100000 | 38,200.975 | 3.1% |
| wide/native/once | 1,572.06629 | 2.2% |
| miss/native/once | 61.80725 | 8.9% |
| hit/native/once | 64.42409 | 8.9% |
| insert/native/once/1 | 1,355.24645 | 0.7% |
| insert/native/once/100 | 9,692.40167 | 23.5% |
| insert/native/once/1000 | 84,735.418 | 36.4% |
| insert/native/once/10000 | 727,122.32 | 13.7% |
| autocommit/native/once/20 | 23,379.968 | 46.3% |
| generated/native/once/100 | 10,580.20233 | 19.4% |
| update/native/once/1 | 1,300.31025 | 4.0% |
| erase/native/once/1 | 1,289.71475 | 4.9% |
| update/native/once/100 | 10,006.69267 | 11.6% |
| erase/native/once/100 | 8,938.65267 | 6.6% |
| scan/driver/once/100 | 126.79334 | 2.8% |
| scan/driver/once/1000 | 473.16147 | 3.5% |
| scan/driver/once/100000 | 40,091.638 | 4.4% |
| wide/driver/once | 1,540.31356 | 4.7% |
| miss/driver/once | 69.74428 | 6.2% |
| hit/driver/once | 67.19907 | 6.2% |
| insert/driver/once/1 | 1,266.9362 | 3.4% |
| insert/driver/once/100 | 6,855.70233 | 4.5% |
| insert/driver/once/1000 | 65,810.936 | 12.8% |
| insert/driver/once/10000 | 607,699.041 | 2.2% |
| autocommit/driver/once/20 | 24,870.753 | 2.0% |
| generated/driver/once/100 | 6,896.5 | 2.9% |
| update/driver/once/1 | 1,336.20585 | 2.4% |
| erase/driver/once/1 | 1,435.93615 | 0.9% |
| update/driver/once/100 | 8,833.65933 | 12.3% |
| erase/driver/once/100 | 7,773.693 | 13.2% |
| scan/mapping/once/100 | 121.98245 | 6.1% |
| scan/mapping/once/1000 | 464.12425 | 0.7% |
| scan/mapping/once/100000 | 41,760.866 | 2.2% |
| wide/mapping/once | 1,652.40087 | 7.4% |
| miss/mapping/once | 73.08241 | 11.7% |
| hit/mapping/once | 67.7658 | 6.4% |
| insert/mapping/once/1 | 1,380.8634 | 3.4% |
| insert/mapping/once/100 | 9,053.41867 | 4.6% |
| insert/mapping/once/1000 | 67,492.51599 | 3.9% |
| insert/mapping/once/10000 | 683,377.916 | 10.2% |
| autocommit/mapping/once/20 | 27,637.361 | 12.8% |
| scan/native/reuse/100 | 96.87471 | 3.7% |
| scan/native/reuse/1000 | 370.44707 | 5.8% |
| scan/native/reuse/100000 | 40,596.87 | 4.0% |
| wide/native/reuse | 1,529.42706 | 3.5% |
| miss/native/reuse | 42.77497 | 6.3% |
| hit/native/reuse | 45.53291 | 49.8% |
| insert/native/reuse/1 | 1,162.4249 | 17.4% |
| insert/native/reuse/100 | 4,993.03167 | 4.8% |
| insert/native/reuse/1000 | 59,914.791 | 16.9% |
| insert/native/reuse/10000 | 501,103.228 | 5.7% |
| autocommit/native/reuse/20 | 21,541.366 | 5.3% |
| generated/native/reuse/100 | 4,803.713 | 67.5% |
| update/native/reuse/1 | 1,440.7823 | 14.5% |
| erase/native/reuse/1 | 1,488.59165 | 5.4% |
| update/native/reuse/100 | 6,673.55233 | 20.8% |
| erase/native/reuse/100 | 4,673.92567 | 4.6% |
| scan/driver/reuse/100 | 95.13305 | 1.2% |
| scan/driver/reuse/1000 | 398.21268 | 1.8% |
| scan/driver/reuse/100000 | 37,046.604 | 1.9% |
| wide/driver/reuse | 1,468.69905 | 0.5% |
| miss/driver/reuse | 37.23401 | 16.3% |
| hit/driver/reuse | 41.04837 | 3.4% |
| insert/driver/reuse/1 | 1,314.5687 | 5.3% |
| insert/driver/reuse/100 | 9,701.04233 | 8.5% |
| insert/driver/reuse/1000 | 92,106.89 | 3.1% |
| insert/driver/reuse/10000 | 472,886.778 | 9.4% |
| autocommit/driver/reuse/20 | 21,976.972 | 1.4% |
| generated/driver/reuse/100 | 9,810.171 | 5.0% |
| update/driver/reuse/1 | 1,452.6885 | 7.5% |
| erase/driver/reuse/1 | 1,253.70905 | 14.9% |
| update/driver/reuse/100 | 5,286.995 | 42.6% |
| erase/driver/reuse/100 | 4,708.21333 | 8.2% |
| scan/mapping/reuse/100 | 119.91891 | 38.9% |
| scan/mapping/reuse/1000 | 445.62291 | 4.3% |
| scan/mapping/reuse/100000 | 43,119.341 | 0.8% |
| wide/mapping/reuse | 1,643.7525 | 2.1% |
| miss/mapping/reuse | 36.20239 | 4.3% |
| hit/mapping/reuse | 42.65206 | 12.6% |
| insert/mapping/reuse/1 | 1,318.05885 | 8.8% |
| insert/mapping/reuse/100 | 6,772.839 | 10.5% |
| insert/mapping/reuse/1000 | 57,993.225 | 15.7% |
| insert/mapping/reuse/10000 | 446,370.346 | 3.8% |
| autocommit/mapping/reuse/20 | 22,294.123 | 1.0% |
| scan/api/once/100 | 112.05866 | 5.1% |
| scan/api/once/1000 | 429.01118 | 20.8% |
| scan/api/once/100000 | 38,786.03 | 1.1% |
| miss/api/once | 54.06053 | 5.2% |
| hit/api/once | 86.27905 | 28.3% |
| insert/api/once/1 | 1,340.6354 | 9.4% |
| insert/api/once/100 | 6,651.18466 | 28.8% |
| insert/api/once/1000 | 84,989.299 | 27.9% |
| insert/api/once/10000 | 726,635.885 | 10.0% |
| autocommit/api/once/20 | 26,404.526 | 5.6% |
| generated/api/once/100 | 11,537.71033 | 3.5% |
| update/api/once/1 | 1,339.7107 | 39.1% |
| erase/api/once/1 | 1,542.2485 | 3.7% |
| update/api/once/100 | 15,278.94733 | 8.5% |
| erase/api/once/100 | 13,530.65567 | 13.3% |
| miss/api/reuse | 35.86562 | 12.0% |
| hit/api/reuse | 38.29842 | 4.5% |
| insert/api/reuse/1 | 1,207.5494 | 1.3% |
| insert/api/reuse/100 | 9,113.70267 | 30.2% |
| insert/api/reuse/1000 | 82,578.689 | 9.2% |
| insert/api/reuse/10000 | 420,254.03 | 15.2% |
| autocommit/api/reuse/20 | 24,430.433 | 12.9% |
| generated/api/reuse/100 | 5,258.142 | 4.8% |
| update/api/reuse/1 | 1,326.57205 | 8.6% |
| erase/api/reuse/1 | 1,275.59015 | 9.9% |
| update/api/reuse/100 | 6,730.89033 | 8.0% |
| erase/api/reuse/100 | 7,858.55733 | 21.9% |
| bulk/once/100 | 1,797.74833 | 30.2% |
| bulk/reuse/100 | 1,525.862 | 2.1% |
| bulk/count/100 | 1,623.91 | 13.9% |
| bulk/generated/once/100 | 10,564.689 | 3.0% |
| bulk/generated/count/100 | 2,288.86433 | 15.8% |
| bulk/once/1000 | 4,586.364 | 7.0% |
| bulk/reuse/1000 | 5,407.46101 | 113.6% |
| bulk/count/1000 | 6,203.882 | 22.1% |
| bulk/generated/once/1000 | 88,557.298 | 3.1% |
| bulk/generated/count/1000 | 3,718.386 | 8.6% |
| bulk/once/10000 | 29,173.581 | 6.1% |
| bulk/reuse/10000 | 28,295.026 | 9.2% |
| bulk/count/10000 | 26,463.832 | 10.6% |
| bulk/generated/once/10000 | 475,342.285 | 1.9% |
| bulk/generated/count/10000 | 24,687.654 | 2.8% |
| scan/decoder/reuse/100 | 118.35157 | 8.1% |
| scan/decoder/reuse/1000 | 431.5055 | 4.6% |
| scan/decoder/reuse/100000 | 39,546.16 | 4.4% |
| wide/decoder/reuse | 1,565.68489 | 3.6% |
| application/native/1 | 189.74878 | 13.0% |
| application/api/1 | 166.90068 | 3.6% |
| application/native/1000 | 879.86224 | 3.5% |
| application/api/1000 | 911.56441 | 3.0% |
| application/native/100000 | 85,451.048 | 17.2% |
| application/api/100000 | 84,205.434 | 4.4% |
| projection/owning/integers/1 | 88.0934 | 2.0% |
| projection/batch/integers/1 | 77.82613 | 21.6% |
| projection/owning/text/1 | 73.76869 | 8.4% |
| projection/batch/text/1 | 84.98039 | 11.5% |
| projection/owning/integers/1000 | 374.69775 | 3.6% |
| projection/batch/integers/1000 | 344.00757 | 5.1% |
| projection/owning/text/1000 | 423.73826 | 8.2% |
| projection/batch/text/1000 | 422.10678 | 1.6% |
| projection/owning/integers/100000 | 31,966.893 | 1.3% |
| projection/batch/integers/100000 | 28,104.067 | 12.2% |
| projection/owning/text/100000 | 45,678.941 | 2.8% |
| projection/batch/text/100000 | 36,063.403 | 5.8% |
| projection/fields/2 | 7.3343 | 5.7% |
| projection/slots/2 | 6.62857 | 0.3% |
| projection/fields/8 | 35.76352 | 3.4% |
| projection/slots/8 | 24.86022 | 2.7% |
| projection/fields/16 | 113.6943 | 1.6% |
| projection/slots/16 | 50.16018 | 4.4% |
| projection/fields/32 | 316.48735 | 4.5% |
| projection/slots/32 | 97.97315 | 2.3% |
| query/typed | 450.94174 | 4.1% |
| query/dynamic | 467.47119 | 4.3% |
| query/scalar | 231.59847 | 8.0% |
| query/tuple | 423.60167 | 2.7% |
| query/named | 413.84243 | 1.9% |
| query/runtime | 434.62177 | 2.7% |
| query/inner | 547.55746 | 5.8% |
| query/left | 523.85896 | 4.0% |
| query/grouped | 9,318.56767 | 2.3% |
| query/in/1 | 71.92149 | 9.8% |
| query/in/16 | 93.44585 | 12.0% |
| query/in/256 | 295.82398 | 5.3% |
| stream/all | 24,677.371 | 5.0% |
| stream/first | 25,873.334 | 1.7% |
| schema/single | 2,678.02975 | 2.3% |
| schema/multiple | 10,238.11033 | 2.4% |
| select/typed/once/1 | 83.98157 | 3.7% |
| select/typed/reuse/1 | 63.90388 | 13.6% |
| select/dynamic/once/1 | 80.17426 | 1.9% |
| select/dynamic/reuse/1 | 62.10176 | 0.2% |
| select/typed/once/20 | 108.27014 | 2.7% |
| select/typed/reuse/20 | 88.84231 | 4.7% |
| select/dynamic/once/20 | 121.59834 | 11.4% |
| select/dynamic/reuse/20 | 89.25566 | 6.0% |
| select/typed/once/1000 | 1,223.14029 | 2.1% |
| select/typed/reuse/1000 | 1,598.40596 | 29.9% |
| select/dynamic/once/1000 | 1,358.75417 | 7.1% |
| select/dynamic/reuse/1000 | 1,466.23684 | 9.9% |
| select/batch/once/20 | 220.02325 | 3.7% |
| select/batch/reuse/20 | 112.13946 | 39.9% |
| select/stream/once/20 | 112.99567 | 2.0% |
| select/stream/reuse/20 | 96.96298 | 19.7% |
| select/prepare_close | 114.01279 | 5.1% |
| pipeline/native/sequential/100 | 5,376.661 | 10.2% |
| pipeline/native/pipelined/100 | 2,014.228 | 6.0% |
| pipeline/api/sequential/100 | 7,713.551 | 19.6% |
| pipeline/api/pipelined/100 | 2,581.443 | 15.2% |
| pipeline/api/prepared_set/100 | 3,219.155 | 19.8% |
| pipeline/api/once/100 | 2,216.263 | 8.1% |
| pipeline/api/once_set/100 | 2,111.453 | 6.2% |
| pipeline/api/count/100 | 1,669.138 | 11.6% |
| pipeline/native/sequential/1000 | 40,978.389 | 47.2% |
| pipeline/native/pipelined/1000 | 6,574.474 | 12.8% |
| pipeline/api/sequential/1000 | 59,481.479 | 14.9% |
| pipeline/api/pipelined/1000 | 7,401.063 | 8.9% |
| pipeline/api/prepared_set/1000 | 7,309.028 | 18.8% |
| pipeline/api/once/1000 | 8,473.078 | 12.3% |
| pipeline/api/once_set/1000 | 7,601.226 | 8.7% |
| pipeline/api/count/1000 | 4,722.888 | 28.3% |
| pipeline/native/sequential/10000 | 482,162.253 | 3.0% |
| pipeline/native/pipelined/10000 | 58,587.574 | 3.8% |
| pipeline/api/sequential/10000 | 490,301.825 | 6.4% |
| pipeline/api/pipelined/10000 | 60,520.219 | 2.4% |
| pipeline/api/prepared_set/10000 | 56,947.977 | 2.2% |
| pipeline/api/once/10000 | 65,056.946 | 18.5% |
| pipeline/api/once_set/10000 | 60,804.923 | 2.6% |
| pipeline/api/count/10000 | 25,042.953 | 44.5% |
| pipeline/window/8/10000 | 116,097.783 | 4.7% |
| pipeline/window/16/10000 | 93,826.766 | 4.1% |
| pipeline/window/32/10000 | 75,726.093 | 12.7% |
| pipeline/window/64/10000 | 61,917.966 | 14.7% |
| pipeline/window/128/10000 | 54,464.142 | 11.6% |
| construct/typed | 0.01354 | 1.4% |
| construct/dynamic | 0.06815 | 2.5% |
| construct/resolve | 0.00153 | 1.1% |
| construct/projection | 0.01808 | 1.3% |
| construct/owned | 0.01479 | 0.3% |
| construct/in/1 | 0.02873 | 1.6% |
| construct/in/16 | 0.03346 | 2.1% |
| construct/in/256 | 0.18332 | 2.7% |
| construct/copy | 0.03656 | 2.4% |
| construct/move_pair | 0.00861 | 1.1% |
