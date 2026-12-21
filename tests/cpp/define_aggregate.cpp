#include <cstdio>
#include <meta>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

struct item
{
    int id;
    std::string name;
};

template<class T>
struct generator
{
    struct type;

    consteval {
        std::vector<std::meta::info> members;
        for (auto m : std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::current())) {
            auto t = std::meta::type_of(m);
            if (std::meta::dealias(t) == std::meta::dealias(^^std::string))
                t = ^^std::string_view;
            members.push_back(std::meta::data_member_spec(t, {.name = std::meta::identifier_of(m)}));
        }
        std::meta::define_aggregate(^^type, members);
    }
};

using view = generator<item>::type;
static_assert(std::is_aggregate_v<view>);
static_assert(std::is_same_v<decltype(view::name), std::string_view>);

int main()
{
    std::printf("__cpp_impl_reflection = %ld\n", __cpp_impl_reflection);
    view row{.id = 3, .name = "hello"};
    return row.id != 3 || row.name != "hello";
}
