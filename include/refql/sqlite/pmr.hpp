#ifndef REFQL_SQLITE_PMR_H
#define REFQL_SQLITE_PMR_H

#include <refql/detail/pmr.hpp>
#include <refql/sqlite/codec.hpp>

namespace refql::sqlite {

/// Copy the checked TEXT or BLOB directly into the caller's resource.
template<refql::detail::pmr_column T>
[[nodiscard]] result<T> read_value(const row_view& row, int index, std::pmr::memory_resource& resource)
{
    constexpr bool text = std::same_as<typename refql::detail::unwrap_optional<T>::type, std::pmr::string>;
    auto read = [&] {
        if constexpr (refql::detail::is_optional<T>) {
            if constexpr (text) return row.nullable_text(index);
            else return row.nullable_blob(index);
        } else {
            if constexpr (text) return row.text(index);
            else return row.blob(index);
        }
    };
    return read().transform([&](const auto& value) -> T {
        if constexpr (refql::detail::is_optional<T>) {
            if (!value)
                return std::nullopt;
            return T{std::in_place, refql::detail::pmr_copy(*value, resource)};
        } else {
            return refql::detail::pmr_copy(value, resource);
        }
    });
}

template<refql::detail::pmr_column T> requires (!refql::detail::is_optional<T>)
struct codec<T>
{
    static constexpr auto storage = std::same_as<T, std::pmr::string> ? storage_class::text : storage_class::blob;

    static result<void> bind(statement& stmt, int index, const T& value)
    {
        if constexpr (storage == storage_class::text)
            return stmt.bind(index, std::string_view(value));
        else
            return stmt.bind(index, std::span(value));
    }

    static result<T> read(const row_view& row, int index)
    {
        return read_value<T>(row, index, *std::pmr::get_default_resource());
    }
};

/// A domain codec can opt into direct, resource-aware reads as well.
template<class T>
    requires (!refql::detail::pmr_column<T>) && requires(const row_view& row, std::pmr::memory_resource& resource) {
        { codec<typename refql::detail::unwrap_optional<T>::type>::read(row, 0, resource) }
            -> std::same_as<result<typename refql::detail::unwrap_optional<T>::type>>;
    }
[[nodiscard]] result<T> read_value(const row_view& row, int index, std::pmr::memory_resource& resource)
{
    if constexpr (refql::detail::is_optional<T>) {
        auto null = row.is_null(index);
        if (!null)
            return refql::unexpected(std::move(null.error()));
        if (*null)
            return std::nullopt;
        using value = typename T::value_type;
        return codec<value>::read(row, index, resource).transform([](value&& item) {
            return T{std::in_place, std::move(item)};
        });
    } else {
        return codec<T>::read(row, index, resource);
    }
}

} // namespace refql::sqlite

#endif // REFQL_SQLITE_PMR_H
