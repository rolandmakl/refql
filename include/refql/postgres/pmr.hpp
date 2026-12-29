#ifndef REFQL_POSTGRES_PMR_H
#define REFQL_POSTGRES_PMR_H

#include <refql/detail/pmr.hpp>
#include <refql/postgres/codec.hpp>

namespace refql::postgres {

template<refql::detail::pmr_column T> requires (!refql::detail::is_optional<T>)
struct codec<T>
{
    static constexpr auto type = std::same_as<T, std::pmr::string> ? data_type::text : data_type::bytea;

    static result<std::string> encode(const T& value)
    {
        if constexpr (type == data_type::text) {
            if (value.find('\0') != value.npos)
                return codec_error("embedded NUL in PostgreSQL text");
            return std::string(value);
        } else {
            if (value.empty())
                return std::string{};
            return std::string(reinterpret_cast<const char*>(value.data()), value.size());
        }
    }

    static result<T> decode(std::string_view bytes, std::pmr::memory_resource& resource)
    {
        if constexpr (type == data_type::text)
            return refql::detail::pmr_copy(bytes, resource);
        else
            return refql::detail::pmr_copy(std::as_bytes(std::span(bytes)), resource);
    }

    static result<T> decode(std::string_view bytes)
    {
        return decode(bytes, *std::pmr::get_default_resource());
    }
};

/// Preserve the ordinary binary OID and NULL checks before allocating.
template<class T>
    requires requires(std::string_view bytes, std::pmr::memory_resource& resource) {
        { codec<typename refql::detail::unwrap_optional<T>::type>::decode(bytes, resource) }
            -> std::same_as<result<typename refql::detail::unwrap_optional<T>::type>>;
    }
[[nodiscard]] result<T> read_value(const row_view& row, int index, std::pmr::memory_resource& resource)
{
    using value = typename refql::detail::unwrap_optional<T>::type;
    constexpr auto type = static_cast<unsigned>(codec<value>::type);
    if constexpr (refql::detail::is_optional<T>) {
        auto bytes = row.nullable_value(index, type);
        if (!bytes)
            return refql::unexpected(std::move(bytes.error()));
        if (!*bytes)
            return std::nullopt;
        return codec<value>::decode(**bytes, resource).transform([](value&& item) {
            return T{std::in_place, std::move(item)};
        });
    } else {
        return row.value(index, type).and_then([&](std::string_view bytes) {
            return codec<value>::decode(bytes, resource);
        });
    }
}

} // namespace refql::postgres

#endif // REFQL_POSTGRES_PMR_H
