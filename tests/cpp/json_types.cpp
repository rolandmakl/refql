#include <refql/json.hpp>
#include <cstdlib>

constexpr bool path_round_trip()
{
    refql::json_path path{"key", 0};
    path.push_back(std::numeric_limits<int>::max());
    std::string_view key;
    int positions[2]{}, count = 0;
    path.visit([&](auto name) { key = name; }, [&](int i) { positions[count++] = i; });
    return path.valid() && key == "key" && count == 2 && positions[0] == 0 &&
           positions[1] == std::numeric_limits<int>::max();
}

static_assert(path_round_trip());
static_assert(!refql::json_path{0xffffffffu}.valid());
static_assert(!std::is_convertible_v<std::string_view, refql::json>);
static_assert(!std::is_convertible_v<refql::json, refql::jsonb>);
static_assert(std::uses_allocator_v<refql::pmr::json, std::pmr::polymorphic_allocator<>>);

int main()
{
    std::string source(256,'z');
    refql::json_path original{source};
    auto copy = original;
    auto path = std::move(original);
    source.clear();
    auto check = [](const auto& path) {
        std::string_view key;
        path.visit([&](auto k) { key = k; }, [](int) { std::abort(); });
        if (key != std::string(256,'z')) std::abort();
    };
    check(copy);
    check(path);
    for (int i = 1; i < 64; ++i) path.push_back(i);
    if (!path.valid()) return 1;
    path.push_back(1);
    if (path.valid()) return 1;

    std::pmr::monotonic_buffer_resource arena;
    refql::pmr::vector<refql::pmr::json> docs(&arena);
    docs.emplace_back(R"({"document":"allocated in the arena"})");
    docs.push_back(docs.front());
    return docs.back().get_allocator().resource() != &arena || docs[0] != docs[1];
}
