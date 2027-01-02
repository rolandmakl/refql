#ifndef REFQL_VIEW_H
#define REFQL_VIEW_H

#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <refql/detail/optional.hpp>
#include <refql/reflection/entity.hpp>

namespace refql {

namespace detail {

using byte_view = std::span<const std::byte>;

// A column is one codec value, even if its custom C++ type is itself a record.
template<class T> struct view_value { using type = T; };
template<> struct view_value<std::string> { using type = std::string_view; };
template<> struct view_value<std::vector<std::byte>> { using type = byte_view; };
template<owning_document T> struct view_value<T> { using type = document<T::binary, std::string_view>; };
template<class T> struct view_value<std::optional<T>>
{
    using type = std::optional<typename view_value<T>::type>;
};

template<class T>
using view_value_t = typename view_value<T>::type;

template<reflected_record T>
struct view_record
{
    struct type;

    consteval {
        std::vector<std::meta::info> fields;
        template for (constexpr auto field : entity_descriptor<T>::members) {
            using member = [:std::meta::type_of(field):];
            fields.push_back(std::meta::data_member_spec(^^view_value_t<member>,
                {.name = std::meta::identifier_of(field)}));
        }
        std::meta::define_aggregate(^^type, fields);
    }

    // Recover T through ADL without adding members to the generated aggregate.
    friend auto view_origin(const type&) { return std::type_identity<T>{}; }
};

} // namespace detail

/// A callback-scoped aggregate with the C++ names of T's persisted members.
template<reflected_record T>
using view_t = typename detail::view_record<T>::type;

/// Copy a borrowed projection into independent storage before returning from the callback.
template<class V>
[[nodiscard]] auto own(const V& value)
{
    if constexpr (requires { view_origin(value); }) {
        using T = typename decltype(view_origin(value))::type;
        T output{};
        constexpr auto fields = entity_descriptor<T>::members;
        template for (constexpr auto i : std::views::iota(std::size_t{}, fields.size())) {
            constexpr auto source = record_descriptor<V>::members[i];
            output.[:fields[i]:] = refql::own(value.[:source:]);
        }
        return output;
    } else if constexpr (detail::borrowed_document<V>) {
        return detail::document<V::binary, std::string>(value.text());
    } else if constexpr (std::same_as<V, std::string_view>) {
        return std::string(value);
    } else if constexpr (std::same_as<V, detail::byte_view>) {
        return std::vector<std::byte>(std::from_range, value);
    } else if constexpr (detail::is_optional<V>) {
        return value.transform([](const auto& item) { return refql::own(item); });
    } else {
        return value;
    }
}

template<class... V>
[[nodiscard]] auto own(const std::tuple<V...>& values)
{
    return std::apply([](const auto&... items) { return std::make_tuple(refql::own(items)...); }, values);
}

} // namespace refql

#endif // REFQL_VIEW_H
