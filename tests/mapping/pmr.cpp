#include <refql/pmr.hpp>
#include <refql/pmr.hpp>
#include "../../benchmarks/common/counting_resource.hpp"

#include <cstdlib>
#include <iostream>

#define CHECK(expr) do { if (!(expr)) { std::cerr << __LINE__ << ": " #expr "\n"; std::abort(); } } while (false)

struct code { int value; };
struct item
{
    [[=refql::primary_key{}]] int id;
    [[=refql::transient{}]] std::string scratch;
    [[=refql::column{"display name"}]] std::string label;
    std::vector<std::byte> content;
    std::optional<std::string> comment;
    std::optional<std::vector<std::byte>> thumbnail;
    code category;
};

using record = refql::pmr_record<item>;
using bytes = std::pmr::vector<std::byte>;
static_assert(std::is_aggregate_v<record>);
static_assert(refql::record_descriptor<record>::members.size() == 6);
static_assert(refql::record_descriptor<record>::names[1] == "label");
static_assert(std::same_as<decltype(record::id), int>);
static_assert(std::same_as<decltype(record::label), std::pmr::string>);
static_assert(std::same_as<decltype(record::content), bytes>);
static_assert(std::same_as<decltype(record::comment), std::optional<std::pmr::string>>);
static_assert(std::same_as<decltype(record::thumbnail), std::optional<bytes>>);
static_assert(std::same_as<decltype(record::category), code>);

int main()
{
    bench::counting_resource counter;
    auto* a = counter.allocate(256, 64);
    auto* b = counter.allocate(32);
    counter.deallocate(a, 256, 64);
    auto* c = counter.allocate(16);
    CHECK(counter.stats().bytes == 304 && counter.stats().live == 48 && counter.stats().peak == 288);
    counter.deallocate(b, 32);
    counter.deallocate(c, 16);
    CHECK(counter.stats().allocations == 3 && counter.stats().deallocations == 3 && !counter.stats().live);

    bench::counting_resource resource, other;
    {
        auto row = refql::materialize_pmr(item{1, "ignored", std::string(256, 'x'),
            std::vector<std::byte>(512, std::byte{7}), "short", std::vector<std::byte>{}, {42}}, resource);
        static_assert(std::same_as<decltype(row), record>);
        CHECK(row.id == 1 && row.label.size() == 256 && row.category.value == 42);
        CHECK(row.content.at(511) == std::byte{7} && *row.comment == "short" && row.thumbnail->empty());
        CHECK(row.label.get_allocator().resource() == &resource);
        CHECK(row.content.get_allocator().resource() == &resource);
        CHECK(row.comment->get_allocator().resource() == &resource);
        CHECK(row.thumbnail->get_allocator().resource() == &resource);
        auto copied = refql::materialize_pmr(row, other);
        static_assert(std::same_as<decltype(copied), record>);
        CHECK(copied.label == row.label && copied.content == row.content);
        CHECK(copied.label.get_allocator().resource() == &other);
        CHECK(copied.thumbnail->get_allocator().resource() == &other);
        CHECK(resource.stats().peak >= 768 && resource.stats().bytes == resource.stats().live);
        auto from_view = refql::materialize_pmr(refql::view_t<item>{
            2, std::string_view{"a\0b", 3}, {}, {}, {}, {12}}, resource);
        static_assert(std::same_as<decltype(from_view), record>);
        CHECK(from_view.label.size() == 3 && !from_view.comment && !from_view.thumbnail);
        CHECK(from_view.content.get_allocator().resource() == &resource);
    }
    CHECK(resource.stats().live == 0 && other.stats().live == 0);
    CHECK(resource.stats().allocations == resource.stats().deallocations);
    bench::counting_resource none(*std::pmr::null_memory_resource());
    try {
        item input{};
        input.label.assign(256, 'x');
        (void)refql::materialize_pmr(input, none);
        CHECK(false);
    } catch (const std::bad_alloc&) {}
    CHECK(none.stats().allocations == 0 && !none.stats().live);
    alignas(std::max_align_t) std::byte storage[4096];
    std::pmr::monotonic_buffer_resource arena(storage, sizeof(storage), &none);
    for (int i = 0; i < 10; ++i) {
        {
            item input{};
            input.content.resize(1024);
            auto owned = refql::materialize_pmr(input, arena);
            CHECK(owned.content.get_allocator().resource() == &arena);
        }
        arena.release();
    }
}
