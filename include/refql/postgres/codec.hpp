#ifndef REFQL_POSTGRES_CODEC_H
#define REFQL_POSTGRES_CODEC_H

#include <algorithm>
#include <array>
#include <bit>
#include <refql/decimal.hpp>
#include <refql/json.hpp>
#include <refql/temporal.hpp>
#include <cmath>
#include <concepts>
#include <cstring>
#include <limits>
#include <span>
#include <utility>

#include <refql/detail/integer.hpp>
#include <refql/detail/optional.hpp>
#include <refql/postgres/connection.hpp>
#include <refql/refql.hpp>

namespace refql::postgres {

// Built-in PostgreSQL type OIDs. Binary parameters and results use the
// same representation regardless of the connection's display settings.
enum class data_type : unsigned
{
    boolean = 16,
    bytea = 17,
    bigint = 20,
    smallint = 21,
    integer = 23,
    text = 25,
    real = 700,
    double_precision = 701,
    timestamptz = 1184,
    uuid = 2950,
    json = 114,
    jsonb = 3802,
    date = 1082,
    time = 1083,
    timestamp = 1114,
    interval = 1186,
    numeric = 1700,
    boolean_array = 1000,
    bytea_array = 1001,
    smallint_array = 1005,
    integer_array = 1007,
    text_array = 1009,
    bigint_array = 1016,
    real_array = 1021,
    double_precision_array = 1022,
    timestamptz_array = 1185,
    uuid_array = 2951,
    json_array = 199,
    jsonb_array = 3807,
    date_array = 1182,
    time_array = 1183,
    timestamp_array = 1115,
    interval_array = 1187,
    numeric_array = 1231,
};

inline refql::unexpected<error> codec_error(std::string message)
{
    return refql::unexpected(error{-1, -1, std::move(message), "codec"});
}

template<class T>
struct codec;

template<class T>
concept codable = std::same_as<T, std::remove_cvref_t<T>>
    && requires(const T& value, std::string_view bytes) {
        { codec<T>::type } -> std::same_as<const data_type&>;
        { codec<T>::encode(value) } -> std::same_as<result<std::string>>;
        { codec<T>::decode(bytes) } -> std::same_as<result<T>>;
    };

namespace detail {

// Conversion between host order and PostgreSQL's network order is symmetric.
template<std::integral T>
constexpr T network_order(T value) noexcept
{
    static_assert(std::endian::native == std::endian::little || std::endian::native == std::endian::big);
    if constexpr (std::endian::native == std::endian::little) {
        using bytes = std::array<std::byte, sizeof(T)>;
        const auto host = std::bit_cast<bytes>(value);
        bytes reversed{};
        std::reverse_copy(host.begin(), host.end(), reversed.begin());
        return std::bit_cast<T>(reversed);
    }
    return value;
}

template<std::integral T>
std::string pack(T value)
{
    value = network_order(value);
    return std::string(reinterpret_cast<const char*>(&value), sizeof(T));
}

template<std::integral T>
result<T> unpack(std::string_view bytes)
{
    if (bytes.size() != sizeof(T))
        return codec_error("wrong binary length");
    T value;
    std::memcpy(&value, bytes.data(), sizeof(T));
    return network_order(value);
}

} // namespace detail

using date = std::chrono::sys_days;
using timestamp = std::chrono::local_time<std::chrono::microseconds>;
using timestamptz = std::chrono::sys_time<std::chrono::microseconds>;

using refql::time_of_day;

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

template<refql::detail::owning_document T>
struct codec<T>
{
    static constexpr auto type = T::binary ? data_type::jsonb : data_type::json;
    static result<std::string> encode(const T& v)
    {
        if (v.text().find('\0') != std::string_view::npos) return codec_error("embedded NUL in JSON");
        std::string bytes;
        bytes.reserve(v.text().size() + T::binary);
        if constexpr (T::binary) bytes.push_back('\1');
        bytes.append(v.text());
        return bytes;
    }
    static result<std::string_view> view(std::string_view bytes)
    {
        if constexpr (T::binary) {
            if (bytes.empty() || bytes.front() != 1) return codec_error("unsupported JSONB version");
            bytes.remove_prefix(1);
        }
        return bytes;
    }
    static result<T> decode(std::string_view bytes)
    { return view(bytes).transform([](auto text) { return T(text); }); }
    static result<T> decode(std::string_view bytes, std::pmr::memory_resource& r)
        requires std::same_as<typename T::storage_type, std::pmr::string>
    { return view(bytes).transform([&](auto text) { return T(text, r); }); }
};

template<> struct codec<json_kind>
{
    static constexpr auto type = data_type::integer;
    static result<std::string> encode(json_kind v) { return detail::pack<std::int32_t>(int(v)); }
    static result<json_kind> decode(std::string_view bytes)
    {
        auto n = detail::unpack<std::int32_t>(bytes);
        if (!n || *n < 0 || *n > int(json_kind::object)) return codec_error("invalid JSON kind");
        return static_cast<json_kind>(*n);
    }
};

template<refql::detail::decimal_value T>
struct codec<T>
{
    static constexpr auto type = data_type::bigint;
    static result<std::string> encode(T v) { return detail::pack<std::int64_t>(v.raw()); }
    static result<T> decode(std::string_view bytes)
    {
        auto n = detail::unpack<std::int64_t>(bytes);
        if (!n) return codec_error("invalid decimal coefficient");
        return T::from_raw(*n);
    }
};

template<refql::detail::fixed_duration T>
struct codec<T>
{
    static constexpr auto type = data_type::bigint;
    static result<std::string> encode(T value)
    {
        if (!std::in_range<std::int64_t>(value.count())) return codec_error("duration out of range");
        return detail::pack<std::int64_t>(value.count());
    }
    static result<T> decode(std::string_view bytes)
    {
        auto n = detail::unpack<std::int64_t>(bytes);
        if (!n || !std::in_range<typename T::rep>(*n)) return codec_error("invalid duration");
        return T{*n};
    }
};

template<>
struct codec<std::chrono::sys_time<std::chrono::milliseconds>>
{
    using value_type = std::chrono::sys_time<std::chrono::milliseconds>;
    static constexpr auto type = data_type::timestamptz;
    static constexpr std::int64_t epoch = 946684800000;
    static result<std::string> encode(value_type value)
    {
        auto n = value.time_since_epoch().count();
        if (n < -211813488000000LL + epoch || n >= 9223371331200000LL + epoch)
            return codec_error("timestamp outside PostgreSQL range");
        return detail::pack<std::int64_t>((n - epoch) * 1000);
    }
    static result<value_type> decode(std::string_view bytes)
    {
        auto n = detail::unpack<std::int64_t>(bytes);
        if (!n || *n % 1000 != 0) return codec_error("invalid or fractional millisecond timestamp");
        return value_type{std::chrono::milliseconds{*n / 1000 + epoch}};
    }
};

template<refql::detail::integer_value T>
struct codec<T>
{
    static constexpr int digits = std::numeric_limits<T>::digits;
    using wire = std::conditional_t<digits <= 15, std::int16_t,
                 std::conditional_t<digits <= 31, std::int32_t, std::int64_t>>;
    static constexpr data_type type = digits <= 15 ? data_type::smallint
        : digits <= 31 ? data_type::integer : data_type::bigint;

    static result<std::string> encode(T n)
    {
        if (!std::in_range<wire>(n))
            return codec_error("integer outside PostgreSQL range");
        return detail::pack(static_cast<wire>(n));
    }

    static result<T> decode(std::string_view bytes)
    {
        auto n = detail::unpack<wire>(bytes);
        if (!n)
            return refql::unexpected(std::move(n.error()));
        if (!std::in_range<T>(*n))
            return codec_error("integer outside member range");
        return static_cast<T>(*n);
    }
};

template<>
struct codec<bool>
{
    static constexpr auto type = data_type::boolean;
    static result<std::string> encode(bool value) { return std::string(1, char(value)); }
    static result<bool> decode(std::string_view bytes)
    {
        if (bytes.size() != 1 || (bytes[0] != 0 && bytes[0] != 1))
            return codec_error("invalid boolean");
        return bytes[0] == 1;
    }
};

template<class T> requires (std::same_as<T, float> || std::same_as<T, double>)
struct codec<T>
{
    using bits = std::conditional_t<std::same_as<T, float>, std::uint32_t, std::uint64_t>;
    static constexpr auto type = std::same_as<T, float> ? data_type::real : data_type::double_precision;

    static result<std::string> encode(T value)
    {
        if (!std::isfinite(value))
            return codec_error("non-finite floating point input");
        return detail::pack(std::bit_cast<bits>(value));
    }

    static result<T> decode(std::string_view bytes)
    {
        auto raw = detail::unpack<bits>(bytes);
        if (!raw)
            return refql::unexpected(std::move(raw.error()));
        auto value = std::bit_cast<T>(*raw);
        if (!std::isfinite(value))
            return codec_error("non-finite floating point result");
        return value;
    }
};

template<>
struct codec<std::string>
{
    static constexpr auto type = data_type::text;
    static result<std::string> encode(const std::string& value)
    {
        if (value.find('\0') != value.npos)
            return codec_error("embedded NUL in PostgreSQL text");
        return value;
    }
    static result<std::string> decode(std::string_view bytes) { return std::string(bytes); }
};

template<>
struct codec<std::vector<std::byte>>
{
    static constexpr auto type = data_type::bytea;
    static result<std::string> encode(const std::vector<std::byte>& value)
    {
        if (value.empty())
            return std::string{};
        return std::string(reinterpret_cast<const char*>(value.data()), value.size());
    }
    static result<std::vector<std::byte>> decode(std::string_view bytes)
    {
        auto view = std::as_bytes(std::span(bytes));
        return std::vector<std::byte>(view.begin(), view.end());
    }
};

template<>
struct codec<std::chrono::sys_seconds>
{
    static constexpr auto type = data_type::timestamptz;
    // PostgreSQL uses microseconds since 2000-01-01 UTC.
    static constexpr std::int64_t epoch = 946684800;
    static constexpr std::int64_t scale = 1'000'000;

    static result<std::string> encode(std::chrono::sys_seconds time)
    {
        auto seconds = time.time_since_epoch().count();
        if (seconds < -211813488000LL + epoch || seconds >= 9223371331200LL + epoch)
            return codec_error("timestamp outside PostgreSQL range");
        return detail::pack<std::int64_t>((seconds - epoch) * scale);
    }

    static result<std::chrono::sys_seconds> decode(std::string_view bytes)
    {
        auto value = detail::unpack<std::int64_t>(bytes);
        if (!value)
            return refql::unexpected(std::move(value.error()));
        if (*value % scale != 0)
            return codec_error("timestamp is infinite or loses subsecond precision");
        return std::chrono::sys_seconds{std::chrono::seconds{*value / scale + epoch}};
    }
};

template<class T>
concept bindable = codable<typename refql::detail::unwrap_optional<T>::type>;

template<bindable T>
[[nodiscard]] result<void> bind_value(parameter_list& params, int index, const T& value)
{
    if constexpr (refql::detail::is_optional<T>) {
        if (!value)
            return params.bind(index, static_cast<unsigned>(codec<typename T::value_type>::type), std::nullopt);
        return bind_value(params, index, *value);
    } else {
        auto bytes = codec<T>::encode(value);
        if (!bytes)
            return refql::unexpected(std::move(bytes.error()));
        return params.bind(index, static_cast<unsigned>(codec<T>::type), std::move(*bytes));
    }
}

template<bindable T>
[[nodiscard]] result<T> read_value(const row_view& row, int index)
{
    using value = typename refql::detail::unwrap_optional<T>::type;
    constexpr auto type = static_cast<unsigned>(codec<value>::type);
    if constexpr (refql::detail::is_optional<T>) {
        auto bytes = row.nullable_value(index, type);
        if (!bytes) REFQL_UNLIKELY
            return refql::unexpected(std::move(bytes.error()));
        if (!*bytes)
            return std::nullopt;
        return codec<value>::decode(**bytes).transform([](value&& v) {
            return T{std::in_place, std::move(v)};
        });
    } else {
        auto bytes = row.value(index, type);
        if (!bytes) REFQL_UNLIKELY
            return refql::unexpected(std::move(bytes.error()));
        return codec<value>::decode(*bytes);
    }
}

} // namespace refql::postgres

#endif // REFQL_POSTGRES_CODEC_H
