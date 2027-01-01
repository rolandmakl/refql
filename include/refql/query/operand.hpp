#ifndef REFQL_OPERAND_H
#define REFQL_OPERAND_H

#include <array>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <refql/reflection/entity.hpp>

namespace refql::detail {

template<class T, std::size_t Index>
using member_at = [:std::meta::type_of(entity_descriptor<T>::members[Index]):];

// Keep repeated types. The alternative index identifies the persisted field.
template<class T, std::size_t... I>
auto operand_types(std::index_sequence<I...>)
    -> std::variant<typename unwrap_optional<member_at<T, I>>::type...>;

template<class T>
using operand_t = decltype(operand_types<T>(
    std::make_index_sequence<entity_descriptor<T>::members.size()>{}));

// Preserve the array extent before a braced list can decay literals to pointers.
struct text_array
{
    std::string_view view;

    template<std::size_t N>
    constexpr text_array(const char (&value)[N]) : view(value, N - (value[N - 1] == '\0')) {}
};

template<class V>
concept text_operand = std::same_as<std::remove_cvref_t<V>, std::string_view>
    || (std::is_bounded_array_v<std::remove_reference_t<V>>
        && std::same_as<std::remove_extent_t<std::remove_cvref_t<V>>, char>);

template<class T, class V>
concept compatible_operand =
    (std::same_as<T, std::remove_cvref_t<V>> && std::constructible_from<T, V>)
    || (std::same_as<T, std::string> && text_operand<V>)
    || (std::is_arithmetic_v<T> && std::is_arithmetic_v<std::remove_cvref_t<V>>
        && !std::same_as<std::remove_cvref_t<V>, bool>
        && requires(V value) { T{value}; });

template<class T, class V>
constexpr T own_operand(V&& value)
{
    if constexpr (std::same_as<T, std::string> && std::is_array_v<std::remove_reference_t<V>>)
        return std::string(text_array(value).view);
    else
        return T(std::forward<V>(value));
}

// A temporary view can still point into caller-owned storage. Consume
// only known owners or ranges explicitly exposing rvalue references.
template<class R> inline constexpr bool consume_elements = false;
template<class T, class A> inline constexpr bool consume_elements<std::vector<T, A>> = true;
template<class T, std::size_t N> inline constexpr bool consume_elements<std::array<T, N>> = true;

template<class R>
using operand_reference = std::conditional_t<consume_elements<R>,
    std::ranges::range_rvalue_reference_t<R>, std::ranges::range_reference_t<R>>;

template<class R, class T>
concept operand_range = std::ranges::input_range<R>
    && (!std::convertible_to<R, std::string_view>)
    && (compatible_operand<T, operand_reference<R>>
        || (std::same_as<T, bool> && std::same_as<std::ranges::range_value_t<R>, bool>));

} // namespace refql::detail

#endif // REFQL_OPERAND_H
