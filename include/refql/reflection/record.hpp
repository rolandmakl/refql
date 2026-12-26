#ifndef REFQL_RECORD_H
#define REFQL_RECORD_H

#include <array>
#include <concepts>
#include <meta>
#include <string_view>
#include <type_traits>

namespace refql {

namespace detail {

template<class T>
consteval bool has_public_fields()
{
    // Inspect even inaccessible fields so we never silently map a partial record.
    constexpr auto context = std::meta::access_context::unchecked();
    if (!std::meta::bases_of(^^T, context).empty())
        return false;

    const auto fields = std::meta::nonstatic_data_members_of(^^T, context);
    for (const auto field : fields) {
        if (!std::meta::is_public(field) || !std::meta::has_identifier(field)
            || std::meta::is_bit_field(field))
            return false;
    }
    return !fields.empty();
}

} // namespace detail

template<class T>
concept reflected_record = std::is_class_v<T> && std::same_as<T, std::remove_cv_t<T>>
    && requires { sizeof(T); } && detail::has_public_fields<T>();

template<reflected_record T>
struct record_descriptor
{
    // Expansion statements require a stable member sequence during compilation.
    static constexpr auto members = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::unchecked()));

    static constexpr auto names = [] consteval {
        std::array<std::string_view, members.size()> result{};
        for (std::size_t i = 0; i < members.size(); ++i)
            result[i] = std::meta::identifier_of(members[i]);
        return result;
    }();
};

template<class T, class Visitor>
    requires reflected_record<std::remove_const_t<T>>
constexpr void visit_fields(T& object, Visitor&& visit)
{
    using descriptor = record_descriptor<std::remove_const_t<T>>;
    template for (constexpr auto field : descriptor::members) {
        visit(std::meta::identifier_of(field), object.[:field:]);
    }
}

} // namespace refql

#endif // REFQL_RECORD_H
