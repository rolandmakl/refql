#ifndef REFQL_POSTGRES_TYPES_H
#define REFQL_POSTGRES_TYPES_H

#include <array>
#include <cstddef>
#include <refql/postgres/codec.hpp>

namespace refql::postgres {

struct uuid
{
    std::array<std::byte, 16> bytes{};
    auto operator<=>(const uuid&) const = default;
    [[nodiscard]] static result<uuid> parse(std::string_view);
    [[nodiscard]] std::string to_string() const;
};

struct json { std::string text; bool operator==(const json&) const = default; };
struct jsonb { std::string text; bool operator==(const jsonb&) const = default; };
struct numeric { std::string text; bool operator==(const numeric&) const = default; };

using date = std::chrono::sys_days;
using timestamp = std::chrono::local_time<std::chrono::microseconds>;
using timestamptz = std::chrono::sys_time<std::chrono::microseconds>;

struct time_of_day
{
    std::chrono::microseconds since_midnight{};
    auto operator<=>(const time_of_day&) const = default;
};

struct interval
{
    std::int32_t months{};
    std::int32_t days{};
    std::chrono::microseconds time{};
    bool operator==(const interval&) const = default;
};

template<>
struct codec<uuid>
{
    static constexpr auto type = data_type::uuid;
    static result<std::string> encode(const uuid&);
    static result<uuid> decode(std::string_view);
};

template<>
struct codec<json>
{
    static constexpr auto type = data_type::json;
    static result<std::string> encode(const json&);
    static result<json> decode(std::string_view);
};

template<>
struct codec<jsonb>
{
    static constexpr auto type = data_type::jsonb;
    static result<std::string> encode(const jsonb&);
    static result<jsonb> decode(std::string_view);
};

template<>
struct codec<numeric>
{
    static constexpr auto type = data_type::numeric;
    static result<std::string> encode(const numeric&);
    static result<numeric> decode(std::string_view);
};

template<>
struct codec<date>
{
    static constexpr auto type = data_type::date;
    static result<std::string> encode(const date&);
    static result<date> decode(std::string_view);
};

template<>
struct codec<time_of_day>
{
    static constexpr auto type = data_type::time;
    static result<std::string> encode(const time_of_day&);
    static result<time_of_day> decode(std::string_view);
};

template<>
struct codec<timestamp>
{
    static constexpr auto type = data_type::timestamp;
    static result<std::string> encode(const timestamp&);
    static result<timestamp> decode(std::string_view);
};

template<>
struct codec<timestamptz>
{
    static constexpr auto type = data_type::timestamptz;
    static result<std::string> encode(const timestamptz&);
    static result<timestamptz> decode(std::string_view);
};

template<>
struct codec<interval>
{
    static constexpr auto type = data_type::interval;
    static result<std::string> encode(const interval&);
    static result<interval> decode(std::string_view);
};

namespace detail {

constexpr data_type array_type(data_type element)
{
    switch (element) {
    case data_type::boolean: return data_type::boolean_array;
    case data_type::bytea: return data_type::bytea_array;
    case data_type::smallint: return data_type::smallint_array;
    case data_type::integer: return data_type::integer_array;
    case data_type::text: return data_type::text_array;
    case data_type::bigint: return data_type::bigint_array;
    case data_type::real: return data_type::real_array;
    case data_type::double_precision: return data_type::double_precision_array;
    case data_type::timestamptz: return data_type::timestamptz_array;
    case data_type::uuid: return data_type::uuid_array;
    case data_type::json: return data_type::json_array;
    case data_type::jsonb: return data_type::jsonb_array;
    case data_type::date: return data_type::date_array;
    case data_type::time: return data_type::time_array;
    case data_type::timestamp: return data_type::timestamp_array;
    case data_type::interval: return data_type::interval_array;
    case data_type::numeric: return data_type::numeric_array;
    default: return data_type{};
    }
}

result<std::size_t> array_header(std::string_view&, data_type);
result<std::optional<std::string_view>> array_element(std::string_view&);

} // namespace detail

/// One-dimensional, one-based array. An optional array represents SQL NULL.
template<codable T> requires (detail::array_type(codec<T>::type) != data_type{})
struct array
{
    std::vector<std::optional<T>> values;
    bool operator==(const array&) const = default;
};

template<codable T>
struct codec<array<T>>
{
    static constexpr auto type = detail::array_type(codec<T>::type);

    static result<std::string> encode(const array<T>& value)
    {
        if (!std::in_range<std::int32_t>(value.values.size()))
            return codec_error("array too large");
        std::string bytes = detail::pack<std::int32_t>(!value.values.empty());
        bytes += detail::pack<std::int32_t>(0);
        bytes += detail::pack(static_cast<std::uint32_t>(codec<T>::type));
        if (value.values.empty())
            return bytes;
        bytes += detail::pack<std::int32_t>(value.values.size());
        bytes += detail::pack<std::int32_t>(1);
        for (const auto& item : value.values) {
            if (!item) {
                bytes[7] = 1; // has-null flag, in network byte order
                bytes += detail::pack<std::int32_t>(-1);
                continue;
            }
            auto encoded = codec<T>::encode(*item);
            if (!encoded)
                return refql::unexpected(encoded.error());
            if (!std::in_range<std::int32_t>(encoded->size()))
                return codec_error("array element too large");
            bytes += detail::pack<std::int32_t>(encoded->size());
            bytes += *encoded;
        }
        return bytes;
    }

    static result<array<T>> decode(std::string_view bytes)
    {
        auto count = detail::array_header(bytes, codec<T>::type);
        if (!count)
            return refql::unexpected(count.error());
        array<T> result;
        result.values.reserve(*count);
        for (std::size_t i = 0; i < *count; ++i) {
            auto item = detail::array_element(bytes);
            if (!item)
                return refql::unexpected(item.error());
            if (!*item) {
                result.values.emplace_back();
                continue;
            }
            auto value = codec<T>::decode(**item);
            if (!value)
                return refql::unexpected(value.error());
            result.values.emplace_back(std::move(*value));
        }
        if (!bytes.empty())
            return codec_error("trailing bytes in array");
        return result;
    }
};

} // namespace refql::postgres

#endif // REFQL_POSTGRES_TYPES_H
