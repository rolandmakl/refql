#ifndef REFQL_BENCH_RENDERER_ALLOCATIONS_H
#define REFQL_BENCH_RENDERER_ALLOCATIONS_H

#include <cstddef>

namespace memory {
struct counts {
    std::size_t calls{}, bytes{}, live{}, peak{};
};
void start();
counts stop();
} // namespace memory

#endif // REFQL_BENCH_RENDERER_ALLOCATIONS_H
