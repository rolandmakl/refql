#ifndef REFQL_INTEGER_H
#define REFQL_INTEGER_H

#include <concepts>

namespace refql::detail {

// std::in_range accepts signed and unsigned integers, excluding character
// types such as plain char, wchar_t and char8_t. Keep int8_t/uint8_t support.
template<class T>
concept integer_value =
    std::same_as<T, signed char> || std::same_as<T, unsigned char> ||
    std::same_as<T, short> || std::same_as<T, unsigned short> ||
    std::same_as<T, int> || std::same_as<T, unsigned int> ||
    std::same_as<T, long> || std::same_as<T, unsigned long> ||
    std::same_as<T, long long> || std::same_as<T, unsigned long long>;

} // namespace refql::detail

#endif // REFQL_INTEGER_H
