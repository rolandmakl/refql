#pragma once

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

// std::in_range accepts signed and unsigned integers, excluding character
// types such as plain char, wchar_t and char8_t. Keep int8_t/uint8_t support.
template<class T>
concept integer_value =
    std::same_as<T, signed char> || std::same_as<T, unsigned char> ||
    std::same_as<T, short> || std::same_as<T, unsigned short> ||
    std::same_as<T, int> || std::same_as<T, unsigned int> ||
    std::same_as<T, long> || std::same_as<T, unsigned long> ||
    std::same_as<T, long long> || std::same_as<T, unsigned long long>;

template<class T>
inline constexpr bool is_optional = false;

template<class T>
inline constexpr bool is_optional<std::optional<T>> = true;

} // namespace detail

template<detail::integer_value T>
struct codec<T>
{
    static constexpr auto storage = storage_class::integer;

    static result<void> bind(statement& stmt, int index, T value)
    {
        return stmt.bind(index, value);
    }

    static result<T> read(const row_view& row, int index)
    {
        return row.integer(index).and_then([](std::int64_t value) -> result<T> {
            if (!std::in_range<T>(value))
                return codec_error("INTEGER outside destination range");
            return static_cast<T>(value);
        });
    }
};

template<>
struct codec<bool>
{
    static constexpr auto storage = storage_class::integer;

    static result<void> bind(statement& stmt, int index, bool value)
    {
        return stmt.bind(index, value ? 1 : 0);
    }

    static result<bool> read(const row_view& row, int index)
    {
        return row.integer(index).and_then([](std::int64_t value) -> result<bool> {
            if (value != 0 && value != 1)
                return codec_error("boolean requires INTEGER 0 or 1");
            return value == 1;
        });
    }
};

template<class T>
    requires (std::same_as<T, float> || std::same_as<T, double>)
struct codec<T>
{
    static constexpr auto storage = storage_class::real;

    static result<void> bind(statement& stmt, int index, T value)
    {
        return stmt.bind(index, static_cast<double>(value));
    }

    static result<T> read(const row_view& row, int index)
    {
        return row.real(index).and_then([](double value) -> result<T> {
            if (!std::isfinite(value))
                return codec_error("expected a finite REAL");
            if constexpr (std::same_as<T, float>) {
                if (std::abs(value) > std::numeric_limits<float>::max())
                    return codec_error("REAL outside float range");
                if (static_cast<double>(static_cast<float>(value)) != value)
                    return codec_error("REAL loses precision as float");
            }
            return static_cast<T>(value);
        });
    }
};

template<>
struct codec<std::string>
{
    static constexpr auto storage = storage_class::text;

    static result<void> bind(statement& stmt, int index, const std::string& value)
    {
        return stmt.bind(index, std::string_view(value));
    }

    static result<std::string> read(const row_view& row, int index)
    {
        return row.text(index).transform([](std::string_view value) {
            return std::string(value);
        });
    }
};

template<>
struct codec<std::vector<std::byte>>
{
    static constexpr auto storage = storage_class::blob;

    static result<void> bind(statement& stmt, int index, const std::vector<std::byte>& value)
    {
        return stmt.bind(index, std::span(value));
    }

    static result<std::vector<std::byte>> read(const row_view& row, int index)
    {
        return row.blob(index).transform([](std::span<const std::byte> bytes) {
            return std::vector<std::byte>(bytes.begin(), bytes.end());
        });
    }
};

template<>
struct codec<std::chrono::sys_seconds>
{
    static constexpr auto storage = storage_class::integer;

    static result<void> bind(statement& stmt, int index, std::chrono::sys_seconds value)
    {
        return bind_value(stmt, index, value.time_since_epoch().count());
    }

    static result<std::chrono::sys_seconds> read(const row_view& row, int index)
    {
        using namespace std::chrono;
        return read_value<seconds::rep>(row, index).transform([](seconds::rep count) {
            return sys_seconds{seconds{count}};
        });
    }
};

template<codable T>
    requires (!detail::is_optional<T>)
struct codec<std::optional<T>>
{
    static constexpr auto storage = codec<T>::storage;

    static result<void> bind(statement& stmt, int index, const std::optional<T>& value)
    {
        return value ? bind_value(stmt, index, *value) : stmt.bind(index, nullptr);
    }

    static result<std::optional<T>> read(const row_view& row, int index)
    {
        auto null = row.is_null(index);
        if (!null)
            return std::unexpected(std::move(null.error()));
        if (*null)
            return std::nullopt;
        return read_value<T>(row, index).transform([](T&& value) {
            return std::optional<T>(std::in_place, std::move(value));
        });
    }
};

} // namespace refql::sqlite
