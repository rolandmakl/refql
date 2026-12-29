#ifndef REFQL_COUNTING_RESOURCE_H
#define REFQL_COUNTING_RESOURCE_H

#include <algorithm>
#include <cstddef>
#include <memory_resource>

namespace bench {

struct allocation_stats
{
    std::size_t allocations{}, deallocations{}, bytes{}, live{}, peak{};
};

// Single-threaded instrumentation. Place above an arena to count client
// requests, or below it to measure the chunks actually obtained upstream.
class counting_resource final : public std::pmr::memory_resource
{
    std::pmr::memory_resource& upstream_;
    allocation_stats stats_;

    void* do_allocate(std::size_t bytes, std::size_t alignment) override
    {
        void* p = upstream_.allocate(bytes, alignment);
        ++stats_.allocations;
        stats_.bytes += bytes;
        stats_.live += bytes;
        stats_.peak = std::max(stats_.peak, stats_.live);
        return p;
    }

    void do_deallocate(void* p, std::size_t bytes, std::size_t alignment) override
    {
        upstream_.deallocate(p, bytes, alignment);
        ++stats_.deallocations;
        stats_.live -= bytes;
    }

    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override
    {
        return this == &other;
    }

public:
    explicit counting_resource(std::pmr::memory_resource& upstream = *std::pmr::new_delete_resource())
        : upstream_(upstream) {}
    counting_resource(const counting_resource&) = delete;
    counting_resource& operator=(const counting_resource&) = delete;
    [[nodiscard]] allocation_stats stats() const noexcept { return stats_; }
};

} // namespace bench

#endif // REFQL_COUNTING_RESOURCE_H
