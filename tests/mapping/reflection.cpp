#include <array>
#include <string_view>
#include <type_traits>
#include <refql/reflection/record.hpp>

namespace {

struct point
{
    static constexpr int dimensions = 2;
    int x;
    double y;
};

struct extended_point
{
    int x;
    double y;
    bool selected;
};

struct empty {};
struct derived : point { int z; };
struct bits { unsigned flag : 1; };
class hidden { int secret; public: int visible; };
union variant { int id; double price; };
struct incomplete;

static_assert(!refql::reflected_record<empty>);
static_assert(!refql::reflected_record<derived>);
static_assert(!refql::reflected_record<bits>);
static_assert(!refql::reflected_record<hidden>);
static_assert(!refql::reflected_record<variant>);
static_assert(!refql::reflected_record<incomplete>);

using namespace std::string_view_literals;
static_assert(refql::record_descriptor<point>::names == std::array{"x"sv, "y"sv});
static_assert(refql::record_descriptor<extended_point>::names.size() == 3);
static_assert(refql::record_descriptor<extended_point>::names[2] == "selected");
static_assert(std::meta::type_of(refql::record_descriptor<point>::members[1]) == ^^double);

} // namespace

int main()
{
    point p{1, 2.5};
    refql::visit_fields(p, [](std::string_view, auto& value) { value *= 2; });
    const auto& view = p;
    std::array<std::string_view, 2> names;
    std::size_t count = 0;
    refql::visit_fields(view, [&](std::string_view name, auto& value) {
        static_assert(std::is_const_v<std::remove_reference_t<decltype(value)>>);
        names.at(count++) = name;
    });
    return names == refql::record_descriptor<point>::names && p.x == 2 && p.y == 5.0 ? 0 : 1;
}
