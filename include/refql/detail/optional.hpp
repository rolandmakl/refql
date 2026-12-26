#ifndef REFQL_OPTIONAL_H
#define REFQL_OPTIONAL_H

#include <optional>

namespace refql::detail {

template<class T>
inline constexpr bool is_optional = false;

template<class T>
inline constexpr bool is_optional<std::optional<T>> = true;

template<class T>
struct unwrap_optional { using type = T; };

template<class T>
struct unwrap_optional<std::optional<T>> { using type = T; };

} // namespace refql::detail

#endif // REFQL_OPTIONAL_H
