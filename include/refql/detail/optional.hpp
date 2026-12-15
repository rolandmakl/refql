#pragma once

#include <optional>

namespace refql::detail {

template<class T>
inline constexpr bool is_optional = false;

template<class T>
inline constexpr bool is_optional<std::optional<T>> = true;

} // namespace refql::detail
