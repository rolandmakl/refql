#ifndef REFQL_DETAIL_PMR_H
#define REFQL_DETAIL_PMR_H

#include <concepts>
#include <cstddef>
#include <memory_resource>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <refql/detail/optional.hpp>

namespace refql::detail {

using pmr_bytes = std::pmr::vector<std::byte>;

template<class T>
concept pmr_column = std::same_as<typename unwrap_optional<T>::type, std::pmr::string>
                  || std::same_as<typename unwrap_optional<T>::type, pmr_bytes>;

inline std::pmr::string pmr_copy(std::string_view text, std::pmr::memory_resource& resource)
{
    return std::pmr::string(text, &resource);
}

inline pmr_bytes pmr_copy(std::span<const std::byte> bytes, std::pmr::memory_resource& resource)
{
    return pmr_bytes(bytes.begin(), bytes.end(), &resource);
}

} // namespace refql::detail

#endif // REFQL_DETAIL_PMR_H
