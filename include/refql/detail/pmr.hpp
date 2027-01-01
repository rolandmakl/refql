#ifndef REFQL_DETAIL_PMR_H
#define REFQL_DETAIL_PMR_H

#include <concepts>
#include <span>
#include <string_view>

#include <refql/detail/optional.hpp>
#include <refql/pmr/types.hpp>

namespace refql::detail {

template<class T>
concept pmr_column = std::same_as<typename unwrap_optional<T>::type, pmr::string>
                  || std::same_as<typename unwrap_optional<T>::type, pmr::bytes>;

inline pmr::string pmr_copy(std::string_view text, std::pmr::memory_resource& resource)
{
    return pmr::string(text, &resource);
}

inline pmr::bytes pmr_copy(std::span<const std::byte> bytes, std::pmr::memory_resource& resource)
{
    return pmr::bytes(bytes.begin(), bytes.end(), &resource);
}

} // namespace refql::detail

#endif // REFQL_DETAIL_PMR_H
