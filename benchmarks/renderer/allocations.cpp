#include "allocations.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>

#ifdef TRACK_ALLOCATIONS
namespace {
// Single-threaded probe. An epoch excludes allocations made by setup and
// keeps a result's later destruction out of the next measurement.
struct header {
    void* raw;
    std::size_t size, epoch;
};

std::size_t epoch;
memory::counts counters;
bool enabled;

void* allocate(std::size_t size, std::size_t alignment)
{
    alignment = std::max(alignment, alignof(header));
    if (size > std::numeric_limits<std::size_t>::max() - alignment - sizeof(header))
        throw std::bad_alloc();
    auto space = size + alignment;
    auto raw = std::malloc(sizeof(header) + space);
    if (!raw) throw std::bad_alloc();
    void* address = static_cast<std::byte*>(raw) + sizeof(header);
    std::align(alignment, std::max<std::size_t>(1, size), address, space);
    auto h = reinterpret_cast<header*>(static_cast<std::byte*>(address) - sizeof(header));
    std::construct_at(h, raw, size, enabled ? epoch : 0);
    if (enabled) {
        ++counters.calls;
        counters.bytes += size;
        counters.live += size;
        counters.peak = std::max(counters.peak, counters.live);
    }
    return address;
}

void release(void* ptr) noexcept
{
    if (!ptr) return;
    auto h = reinterpret_cast<header*>(static_cast<std::byte*>(ptr) - sizeof(header));
    if (enabled && h->epoch == epoch) counters.live -= h->size;
    std::free(h->raw);
}
} // namespace

void* operator new(std::size_t n) { return allocate(n, __STDCPP_DEFAULT_NEW_ALIGNMENT__); }
void* operator new[](std::size_t n) { return ::operator new(n); }
void* operator new(std::size_t n, std::align_val_t a) { return allocate(n, std::size_t(a)); }
void* operator new[](std::size_t n, std::align_val_t a) { return ::operator new(n, a); }
void operator delete(void* p) noexcept { release(p); }
void operator delete[](void* p) noexcept { release(p); }
void operator delete(void* p, std::size_t) noexcept { release(p); }
void operator delete[](void* p, std::size_t) noexcept { release(p); }
void operator delete(void* p, std::align_val_t) noexcept { release(p); }
void operator delete[](void* p, std::align_val_t) noexcept { release(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { release(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { release(p); }

void memory::start() { ++epoch; counters = {}; enabled = true; }
memory::counts memory::stop() { enabled = false; return counters; }
#else
void memory::start() { throw std::logic_error("use the memory executable"); }
memory::counts memory::stop() { return {}; }
#endif
