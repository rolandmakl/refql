#ifndef REFQL_SQLITE_CODEC_H
#define REFQL_SQLITE_CODEC_H

#include <refql/detail/integer.hpp>
#include <refql/detail/optional.hpp>
#include <refql/refql.hpp>
#include <refql/sqlite/statement.hpp>

#include <chrono>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace refql::sqlite {

// Specialize for an owning value type with one non-NULL representation.
template<class T>
struct codec;

template<class T>
concept codable = std::same_as<T, std::remove_cvref_t<T>> &&
    requires(statement& stmt, const row_view& row, int index, const T& value) {
        { codec<T>::storage } -> std::same_as<const storage_class&>;
        requires codec<T>::storage != storage_class::null;
        { codec<T>::bind(stmt, index, value) } -> std::same_as<result<void>>;
        { codec<T>::read(row, index) } -> std::same_as<result<T>>;
    };

[[nodiscard]] std::unexpected<error> codec_error(std::string message);

template<codable T>
[[nodiscard]] constexpr result<void> bind_value(statement& stmt, int parameter, const T& value)
{
    return codec<T>::bind(stmt, parameter, value);
}

template<codable T>
[[nodiscard]] constexpr result<T> read_value(const row_view& row, int column)
{
    return codec<T>::read(row, column);
}

namespace detail {

// Both paths apply the same conversion rules after checked primitive extraction.
template<class T, storage_class Storage>
struct builtin_reader
{
    static constexpr auto storage = Storage;

    static result<T> read(const row_view& row, int index)
    {
        return read_as<T>(row, index);
    }

    static result<std::optional<T>> read_optional(const row_view& row, int index)
    {
        return read_as<std::optional<T>>(row, index);
    }

private:
    template<class Output>
    static result<Output> read_as(const row_view& row, int index)
    {
        if constexpr (Storage == storage_class::integer)
            return decode<Output, std::int64_t>(row, index);
        else if constexpr (Storage == storage_class::real)
            return decode<Output, double>(row, index);
        else if constexpr (Storage == storage_class::text)
            return decode<Output, std::string_view>(row, index);
        else
            return decode<Output, std::span<const std::byte>>(row, index);
    }

    template<class Output, class Primitive>
    static result<Output> decode(const row_view& row, int index)
    {
        Primitive value;
        auto status = row.read_primitive(index, value);
        if constexpr (refql::detail::is_optional<Output>) {
            if (status == extract_status::null)
                return std::nullopt;
        }
        if (status != extract_status::ok) REFQL_UNLIKELY
            return extraction_error(status);
        if constexpr (refql::detail::is_optional<Output>)
            return codec<T>::decode(value).transform([](T&& decoded) {
                return Output(std::in_place, std::move(decoded));
            });
        else
            return codec<T>::decode(value);
    }
};

} // namespace detail

template<refql::detail::integer_value T>
struct codec<T> : detail::builtin_reader<T, storage_class::integer>
{
    static result<void> bind(statement& stmt, int index, T value)
    {
        return stmt.bind(index, value);
    }

    static result<T> decode(std::int64_t value)
    {
        if (!std::in_range<T>(value))
            return codec_error("INTEGER outside destination range");
        return static_cast<T>(value);
    }
};

template<>
struct codec<bool> : detail::builtin_reader<bool, storage_class::integer>
{
    static result<void> bind(statement& stmt, int index, bool value)
    {
        return stmt.bind(index, value ? 1 : 0);
    }

    static result<bool> decode(std::int64_t value)
    {
        if (value != 0 && value != 1)
            return codec_error("boolean requires INTEGER 0 or 1");
        return value == 1;
    }
};

template<class T>
    requires (std::same_as<T, float> || std::same_as<T, double>)
struct codec<T> : detail::builtin_reader<T, storage_class::real>
{
    static result<void> bind(statement& stmt, int index, T value)
    {
        return stmt.bind(index, static_cast<double>(value));
    }

    static result<T> decode(double value)
    {
        if (!std::isfinite(value))
            return codec_error("expected a finite REAL");
        if constexpr (std::same_as<T, float>) {
            if (std::abs(value) > std::numeric_limits<float>::max())
                return codec_error("REAL outside float range");
            if (static_cast<double>(static_cast<float>(value)) != value)
                return codec_error("REAL loses precision as float");
        }
        return static_cast<T>(value);
    }
};

template<>
struct codec<std::string> : detail::builtin_reader<std::string, storage_class::text>
{
    static result<void> bind(statement& stmt, int index, const std::string& value)
    {
        return stmt.bind(index, std::string_view(value));
    }

    static result<std::string> decode(std::string_view value)
    {
        return std::string(value);
    }
};

template<>
struct codec<std::vector<std::byte>> : detail::builtin_reader<std::vector<std::byte>, storage_class::blob>
{
    static result<void> bind(statement& stmt, int index, const std::vector<std::byte>& value)
    {
        return stmt.bind(index, std::span(value));
    }

    static result<std::vector<std::byte>> decode(std::span<const std::byte> bytes)
    {
        return std::vector<std::byte>(bytes.begin(), bytes.end());
    }
};

template<>
struct codec<std::chrono::sys_seconds> : detail::builtin_reader<std::chrono::sys_seconds, storage_class::integer>
{
    static result<void> bind(statement& stmt, int index, std::chrono::sys_seconds value)
    {
        return bind_value(stmt, index, value.time_since_epoch().count());
    }

    static result<std::chrono::sys_seconds> decode(std::int64_t value)
    {
        using namespace std::chrono;
        return codec<seconds::rep>::decode(value).transform([](seconds::rep count) {
            return sys_seconds{seconds{count}};
        });
    }
};

template<codable T>
    requires (!refql::detail::is_optional<T>)
struct codec<std::optional<T>>
{
    static constexpr auto storage = codec<T>::storage;

    static result<void> bind(statement& stmt, int index, const std::optional<T>& value)
    {
        return value ? bind_value(stmt, index, *value) : stmt.bind(index, nullptr);
    }

    static result<std::optional<T>> read(const row_view& row, int index)
    {
        if constexpr (std::derived_from<codec<T>, detail::builtin_reader<T, storage>>) {
            return codec<T>::read_optional(row, index);
        } else {
            // Custom codecs own their row access and only receive non-NULL inputs.
            auto null = row.is_null(index);
            if (!null)
                return std::unexpected(std::move(null.error()));
            if (*null)
                return std::nullopt;
            return read_value<T>(row, index).transform([](T&& value) {
                return std::optional<T>(std::in_place, std::move(value));
            });
        }
    }
};

} // namespace refql::sqlite

#endif // REFQL_SQLITE_CODEC_H
