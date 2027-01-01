#ifndef REFQL_TEST_PMR_CODEC_H
#define REFQL_TEST_PMR_CODEC_H

#include "../../benchmarks/common/counting_resource.hpp"
#include "pmr_domain.hpp"

namespace pmr_tests {

using text = refql::pmr::string;
using bytes = refql::pmr::bytes;
using test::require;

static_assert(std::same_as<text, std::pmr::string>);
static_assert(std::same_as<bytes, std::pmr::vector<std::byte>>);
static_assert(std::same_as<refql::pmr::vector<int>, std::pmr::vector<int>>);
static_assert(std::same_as<refql::pmr::polymorphic_allocator<>, std::pmr::polymorphic_allocator<>>);

template<class Writer>
void bind(Writer& out)
{
    std::pmr::monotonic_buffer_resource source;
    require(bind_value(out, 1, text(512, 'a', &source)));
    require(bind_value(out, 2, bytes{std::byte{0}, std::byte{255}}));
    require(bind_value(out, 3, std::optional<text>{}));
    require(bind_value(out, 4, std::optional<bytes>{}));
    require(bind_value(out, 5, std::optional<text>{std::in_place, &source}));
    require(bind_value(out, 6, std::optional<bytes>{std::in_place, &source}));
}

template<class Row>
void check(const Row& row)
{
    bench::counting_resource resource;
    {
        auto domain = require(read_value<std::optional<label>>(row, 0, resource));
        CHECK(domain && domain->text.size() == 512 && domain->get_allocator().resource() == &resource);
        std::pmr::vector<label> labels(&resource);
        labels.emplace_back(std::string_view("short"));
        labels.push_back(*domain);
        CHECK(labels.front().get_allocator().resource() == &resource);
        CHECK(labels.back().get_allocator().resource() == &resource);
        CHECK(!require(read_value<std::optional<label>>(row, 2, resource)));
        CHECK(!read_value<label>(row, 1, resource));
        auto label = require(read_value<text>(row, 0, resource));
        auto blob = require(read_value<bytes>(row, 1, resource));
        CHECK(label == text(512, 'a') && label.get_allocator().resource() == &resource);
        CHECK(blob.size() == 2 && blob[0] == std::byte{} && blob[1] == std::byte{255});
        CHECK(blob.get_allocator().resource() == &resource);
        CHECK(require(read_value<text>(row, 0)) == label);
        CHECK(require(read_value<std::optional<bytes>>(row, 1)) == blob);
        CHECK(!require(read_value<std::optional<text>>(row, 2, resource)));
        CHECK(!require(read_value<std::optional<bytes>>(row, 3, resource)));
        auto empty = require(read_value<std::optional<text>>(row, 4, resource));
        auto zero = require(read_value<std::optional<bytes>>(row, 5, resource));
        CHECK(empty && empty->empty() && empty->get_allocator().resource() == &resource);
        CHECK(zero && zero->empty() && zero->get_allocator().resource() == &resource);
        auto copy = require(read_value<std::optional<text>>(row, 0, resource));
        CHECK(copy == label && copy->get_allocator().resource() == &resource);
        auto binary = require(read_value<std::optional<bytes>>(row, 1, resource));
        CHECK(binary == blob && binary->get_allocator().resource() == &resource);
        CHECK(!read_value<text>(row, 2, resource));
        CHECK(!read_value<bytes>(row, 3, resource));
        CHECK(!read_value<std::optional<bytes>>(row, 0, resource));
        CHECK(!read_value<text>(row, 1, resource));
        CHECK(!read_value<text>(row, -1, resource));
        CHECK(!read_value<bytes>(row, 6, resource));
        CHECK(resource.stats().live >= 1026);
    }
    CHECK(!resource.stats().live);
    try {
        (void)read_value<text>(row, 0, *std::pmr::null_memory_resource());
        CHECK(false);
    } catch (const std::bad_alloc&) {}
}

} // namespace pmr_tests

#endif // REFQL_TEST_PMR_CODEC_H
