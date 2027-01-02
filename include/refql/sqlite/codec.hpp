#ifndef REFQL_SQLITE_CODEC_H
#define REFQL_SQLITE_CODEC_H

#include <refql/detail/integer.hpp>
#include <refql/detail/optional.hpp>
#include <refql/refql.hpp>
#include <refql/sqlite/statement.hpp>

#include <refql/decimal.hpp>
#include <refql/json.hpp>
#include <refql/temporal.hpp>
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

[[nodiscard]] refql::unexpected<error> codec_error(std::string message);

template<codable T>
[[nodiscard]] result<void> bind_value(statement& stmt, int parameter, const T& value)
{
    return codec<T>::bind(stmt, parameter, value);
}

template<codable T>
[[nodiscard]] result<T> read_value(const row_view& row, int column)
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

// The SQL renderer converts SQLite JSONB at the statement boundary.
// Raw statements use jsonb(?) on writes and json(column) on reads.
template<refql::detail::owning_document T>
struct codec<T>
{
    static constexpr auto storage = T::binary ? storage_class::blob : storage_class::text;
    static result<void> bind(statement& stmt, int index, const T& v)
    {
        if (v.text().find('\0') != std::string_view::npos)
            return codec_error("embedded NUL in JSON");
        return stmt.bind(index, v.text());
    }
    static result<T> read(const row_view& row, int i)
    {
        return row.text(i).transform([](auto text) { return T(text); });
    }
    static result<T> read(const row_view& row, int i, std::pmr::memory_resource& r)
        requires std::same_as<typename T::storage_type, std::pmr::string>
    {
        return row.text(i).transform([&](auto text) { return T(text, r); });
    }
};

template<> struct codec<json_kind> : detail::builtin_reader<json_kind, storage_class::integer>
{
    static result<void> bind(statement& stmt, int index, json_kind v) { return stmt.bind(index, int(v)); }
    static result<json_kind> decode(std::int64_t n)
    {
        if (n < 0 || n > int(json_kind::object)) return codec_error("invalid JSON kind");
        return static_cast<json_kind>(n);
    }
};

template<refql::detail::decimal_value T>
struct codec<T> : detail::builtin_reader<T, storage_class::integer>
{
    static result<void> bind(statement& stmt, int index, T v) { return bind_value(stmt, index, v.raw()); }
    static result<T> decode(std::int64_t n) { return T::from_raw(n); }
};

template<refql::detail::temporal T>
struct codec<T> : detail::builtin_reader<T, storage_class::integer>
{
    static result<void> bind(statement& stmt, int index, T value)
    {
        if constexpr (refql::detail::fixed_duration<T>)
            return bind_value(stmt, index, value.count());
        else if constexpr (std::same_as<T, time_of_day>) {
            if (value.since_midnight.count() < 0 || value.since_midnight > std::chrono::days{1})
                return codec_error("invalid time");
            return bind_value(stmt, index, value.since_midnight.count());
        } else
            return bind_value(stmt, index, value.time_since_epoch().count());
    }

    static result<T> decode(std::int64_t value)
    {
        if constexpr (std::same_as<T, time_of_day>) {
            if (value < 0 || value > 86400000000LL) return codec_error("invalid time");
            return time_of_day{std::chrono::microseconds{value}};
        } else {
            if (!std::in_range<typename T::rep>(value)) return codec_error("temporal value out of range");
            if constexpr (refql::detail::fixed_duration<T>) return T{value};
            else return T{typename T::duration{value}};
        }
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
                return refql::unexpected(std::move(null.error()));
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
