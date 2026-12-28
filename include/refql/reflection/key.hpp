#ifndef REFQL_KEY_H
#define REFQL_KEY_H

#include <tuple>
#include <utility>
#include <refql/reflection/entity.hpp>

namespace refql {

template<class T>
concept crud_entity = table_entity<T> && !entity_descriptor<T>::key_columns.empty();

namespace detail {

template<crud_entity T, std::size_t I = 0>
inline constexpr auto key_member = entity_descriptor<T>::members[entity_descriptor<T>::key_columns[I]];

template<class T, std::size_t I>
using key_part = [:std::meta::type_of(key_member<T, I>):];

template<class T>
using key_sequence = std::make_index_sequence<entity_descriptor<T>::key_columns.size()>;

template<class T, std::size_t... I>
auto key_tuple(std::index_sequence<I...>) -> std::tuple<key_part<T, I>...>;

template<class T, class U>
concept key_argument = std::convertible_to<U, T> && requires(U&& value) { T{std::forward<U>(value)}; };

template<class T>
decltype(auto) key_fields(const T& object)
{
    if constexpr (entity_descriptor<T>::key_columns.size() == 1)
        return (object.[:key_member<T>:]);
    else
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            return std::tie(object.[:key_member<T, I>:]...);
        }(key_sequence<T>{});
}

} // namespace detail

template<crud_entity T>
class composite_key
{
    using storage = decltype(detail::key_tuple<T>(detail::key_sequence<T>{}));
    storage values_;

public:
    template<class... U>
        requires (sizeof...(U) == std::tuple_size_v<storage>)
              && ([]<std::size_t... I>(std::index_sequence<I...>) {
                    return (detail::key_argument<detail::key_part<T, I>, U> && ...);
                 }(detail::key_sequence<T>{}))
    explicit constexpr composite_key(U&&... parts) : values_(std::forward<U>(parts)...) {}

    template<std::size_t I>
    constexpr const auto& get() const & { return std::get<I>(values_); }

    constexpr const auto& values() const & { return values_; }
    constexpr bool operator==(const composite_key&) const = default;
    constexpr auto operator<=>(const composite_key&) const = default;
};

template<crud_entity T>
using key_type_t = std::conditional_t<entity_descriptor<T>::key_columns.size() == 1,
                                      detail::key_part<T, 0>, composite_key<T>>;

template<crud_entity T, class... Parts>
    requires requires(Parts&&... parts) { key_type_t<T>{std::forward<Parts>(parts)...}; }
constexpr key_type_t<T> make_key(Parts&&... parts)
{
    return key_type_t<T>{std::forward<Parts>(parts)...};
}

template<crud_entity T>
constexpr key_type_t<T> key_of(const T& object)
{
    return [&]<std::size_t... I>(std::index_sequence<I...>) {
        return make_key<T>(object.[:detail::key_member<T, I>:]...);
    }(detail::key_sequence<T>{});
}

} // namespace refql

#endif // REFQL_KEY_H
