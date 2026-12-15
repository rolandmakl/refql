#pragma once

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
