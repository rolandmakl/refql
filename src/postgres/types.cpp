#include <refql/postgres/types.hpp>

#include <algorithm>
#include <charconv>

namespace refql::postgres {

result<uuid> uuid::parse(std::string_view text)
{
    if (text.size() != 36)
        return codec_error("expected a canonical UUID");
    uuid value;
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            if (text.front() != '-')
                return codec_error("invalid UUID hyphen");
            text.remove_prefix(1);
        }
        unsigned byte;
        auto end = text.data() + 2;
        auto [p, ec] = std::from_chars(text.data(), end, byte, 16);
        if (p != end || ec != std::errc{})
            return codec_error("invalid UUID byte");
        value.bytes[i] = std::byte(byte);
        text.remove_prefix(2);
    }
    return value;
}

std::string uuid::to_string() const
{
    constexpr auto digits = "0123456789abcdef";
    std::string text;
    text.reserve(36);
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10)
            text += '-';
        auto n = std::to_integer<unsigned>(bytes[i]);
        text += digits[n >> 4];
        text += digits[n & 15];
    }
    return text;
}

result<std::string> codec<uuid>::encode(const uuid& value)
{
    return std::string(reinterpret_cast<const char*>(value.bytes.data()), 16);
}

result<uuid> codec<uuid>::decode(std::string_view bytes)
{
    if (bytes.size() != 16)
        return codec_error("invalid UUID length");
    uuid value;
    std::memcpy(value.bytes.data(), bytes.data(), 16);
    return value;
}

result<std::string> codec<json>::encode(const json& value)
{
    return codec<std::string>::encode(value.text);
}

result<json> codec<json>::decode(std::string_view bytes)
{
    return json{std::string(bytes)};
}

result<std::string> codec<jsonb>::encode(const jsonb& value)
{
    if (value.text.find('\0') != value.text.npos)
        return codec_error("embedded NUL in JSONB");
    return '\1' + value.text;
}

result<jsonb> codec<jsonb>::decode(std::string_view bytes)
{
    if (bytes.empty() || bytes.front() != 1)
        return codec_error("unsupported JSONB version");
    return jsonb{std::string(bytes.substr(1))};
}

// PostgreSQL uses a 2000-01-01 epoch. Reject infinities and unrepresentable
// instants before doing signed arithmetic.
namespace {
constexpr std::int64_t epoch_us = 946684800000000;
constexpr std::int64_t min_us = -211813488000000000;

result<std::string> encode_instant(auto value)
{
    auto n = value.time_since_epoch().count();
    if (n < min_us + epoch_us)
        return codec_error("timestamp before PostgreSQL range");
    return detail::pack<std::int64_t>(n - epoch_us);
}

template<class T>
result<T> decode_instant(std::string_view bytes)
{
    auto n = detail::unpack<std::int64_t>(bytes);
    if (!n || *n < min_us || *n > std::numeric_limits<std::int64_t>::max() - epoch_us)
        return codec_error("timestamp outside microsecond range");
    return T{std::chrono::microseconds(*n + epoch_us)};
}
} // namespace

result<std::string> codec<timestamp>::encode(const timestamp& v) { return encode_instant(v); }
result<timestamp> codec<timestamp>::decode(std::string_view b) { return decode_instant<timestamp>(b); }
result<std::string> codec<timestamptz>::encode(const timestamptz& v) { return encode_instant(v); }
result<timestamptz> codec<timestamptz>::decode(std::string_view b) { return decode_instant<timestamptz>(b); }

result<std::string> codec<date>::encode(const date& value)
{
    auto n = value.time_since_epoch().count();
    if (n < -2451545 + 10957 || n >= 2145031949 + 10957)
        return codec_error("date outside PostgreSQL range");
    return detail::pack<std::int32_t>(n - 10957);
}

result<date> codec<date>::decode(std::string_view bytes)
{
    auto n = detail::unpack<std::int32_t>(bytes);
    if (!n || *n < -2451545 || *n >= 2145031949)
        return codec_error("invalid or infinite date");
    return date{std::chrono::days(*n + 10957)};
}

result<std::string> codec<time_of_day>::encode(const time_of_day& value)
{
    if (value.since_midnight.count() < 0 || value.since_midnight > std::chrono::days(1))
        return codec_error("invalid time");
    return detail::pack<std::int64_t>(value.since_midnight.count());
}

result<time_of_day> codec<time_of_day>::decode(std::string_view bytes)
{
    auto n = detail::unpack<std::int64_t>(bytes);
    if (!n || *n < 0 || *n > 86400000000LL)
        return codec_error("invalid time");
    return time_of_day{std::chrono::microseconds(*n)};
}

result<std::string> codec<interval>::encode(const interval& value)
{
    return detail::pack<std::int64_t>(value.time.count()) + detail::pack(value.days) + detail::pack(value.months);
}

result<interval> codec<interval>::decode(std::string_view bytes)
{
    if (bytes.size() != 16)
        return codec_error("invalid interval");
    return interval{*detail::unpack<std::int32_t>(bytes.substr(12)),
                    *detail::unpack<std::int32_t>(bytes.substr(8, 4)),
                    std::chrono::microseconds(*detail::unpack<std::int64_t>(bytes.substr(0, 8)))};
}

// NUMERIC is a signed sequence of base-10000 digits. Preserve scale,
// including trailing fractional zeroes, without passing through floating point.
result<std::string> codec<numeric>::encode(const numeric& value)
{
    std::string_view text = value.text;
    bool negative = text.starts_with('-');
    if (negative || text.starts_with('+'))
        text.remove_prefix(1);
    auto dot = text.find('.');
    auto whole = text.substr(0, dot);
    auto fraction = dot == text.npos ? std::string_view{} : text.substr(dot + 1);
    if (whole.empty() || whole.size() > 131072 || fraction.size() > 16383
        || whole.find_first_not_of("0123456789") != text.npos || fraction.find_first_not_of("0123456789") != text.npos)
        return codec_error("expected a finite decimal in PostgreSQL range");
    int weight = static_cast<int>((whole.size() + 3) / 4) - 1;
    std::string digits((4 - whole.size() % 4) % 4, '0');
    digits.append(whole).append(fraction).append((4 - fraction.size() % 4) % 4, '0');
    std::string_view groups = digits;
    while (groups.starts_with("0000")) {
        groups.remove_prefix(4);
        --weight;
    }
    while (groups.ends_with("0000"))
        groups.remove_suffix(4);
    std::string bytes = detail::pack<std::uint16_t>(groups.size() / 4);
    bytes += detail::pack<std::int16_t>(groups.empty() ? 0 : weight);
    bytes += detail::pack<std::uint16_t>(negative && !groups.empty() ? 0x4000 : 0);
    bytes += detail::pack<std::uint16_t>(fraction.size());
    while (!groups.empty()) {
        unsigned n = 0;
        std::from_chars(groups.data(), groups.data() + 4, n);
        bytes += detail::pack<std::uint16_t>(n);
        groups.remove_prefix(4);
    }
    return bytes;
}

result<numeric> codec<numeric>::decode(std::string_view bytes)
{
    if (bytes.size() < 8)
        return codec_error("short numeric");
    auto word = [&](int i) { return *detail::unpack<std::uint16_t>(bytes.substr(i * 2, 2)); };
    int count = word(0);
    int weight = *detail::unpack<std::int16_t>(bytes.substr(2, 2));
    int sign = word(2);
    int scale = word(3);
    if (bytes.size() != 8 + 2u * count || (sign != 0 && sign != 0x4000) || scale > 16383)
        return codec_error("invalid or non-finite numeric");
    int whole = std::max(1, (weight + 1) * 4);
    std::string text(whole + scale, '0');
    for (int i = 0; i < count; ++i) {
        int n = word(i + 4);
        if (n >= 10000)
            return codec_error("invalid numeric digit");
        for (int j = 0; j < 4; ++j, n /= 10) {
            int index = whole - (weight - i) * 4 - 1 - j;
            if (index >= whole + scale && n % 10)
                return codec_error("numeric scale mismatch");
            if (index < whole + scale)
                text[index] += n % 10;
        }
    }
    if (scale)
        text.insert(whole, 1, '.');
    text.erase(0, std::min(text.find_first_not_of('0'), std::size_t(whole - 1)));
    if (sign)
        text.insert(0, 1, '-');
    return numeric{std::move(text)};
}

result<std::size_t> detail::array_header(std::string_view& bytes, data_type type)
{
    if (bytes.size() < 12 || *unpack<std::uint32_t>(bytes.substr(8, 4)) != static_cast<unsigned>(type)
        || *unpack<std::uint32_t>(bytes.substr(4, 4)) > 1)
        return codec_error("invalid array header");
    auto dimensions = *unpack<std::int32_t>(bytes.substr(0, 4));
    bytes.remove_prefix(12);
    if (!dimensions)
        return 0;
    if (dimensions != 1 || bytes.size() < 8 || *unpack<std::int32_t>(bytes.substr(4, 4)) != 1)
        return codec_error("expected a one-dimensional one-based array");
    auto count = *unpack<std::uint32_t>(bytes.substr(0, 4));
    bytes.remove_prefix(8);
    if (count > bytes.size() / 4)
        return codec_error("invalid array size");
    return count;
}

result<std::optional<std::string_view>> detail::array_element(std::string_view& bytes)
{
    if (bytes.size() < 4)
        return codec_error("missing array element");
    auto size = *unpack<std::int32_t>(bytes.substr(0, 4));
    bytes.remove_prefix(4);
    if (size == -1)
        return std::nullopt;
    if (size < 0 || static_cast<std::size_t>(size) > bytes.size())
        return codec_error("invalid array element size");
    auto value = bytes.substr(0, size);
    bytes.remove_prefix(size);
    return value;
}

} // namespace refql::postgres
