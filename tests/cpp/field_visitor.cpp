#include <array>
#include <iostream>
#include <meta>
#include <string>
#include <string_view>
#include <type_traits>

struct record {
    int id;
    std::string name;
};

template<class T, class Visitor>
void visit_fields(T& object, Visitor visit)
{
    constexpr auto context = std::meta::access_context::current();
    // Keep the member sequence alive beyond the enumeration's constant evaluation.
    static constexpr auto fields = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^T, context));

    template for (constexpr auto field : fields) {
        visit(std::meta::identifier_of(field), object.[:field:]);
    }
}

int main()
{
    std::cout << "__cpp_impl_reflection=" << __cpp_impl_reflection
              << " __cpp_expansion_statements=" << __cpp_expansion_statements << '\n';
    record row{7, "Ada"};
    std::array<std::string_view, 2> names{};
    std::size_t count = 0;
    visit_fields(row, [&](std::string_view name, auto& value) {
        names.at(count++) = name;
        if constexpr (std::is_same_v<decltype(value), int&>)
            ++value;
        else
            value += " Lovelace";
    });
    return count == 2 && names[0] == "id" && names[1] == "name"
        && row.id == 8 && row.name == "Ada Lovelace" ? 0 : 1;
}
