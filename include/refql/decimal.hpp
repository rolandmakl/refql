#ifndef REFQL_DECIMAL_H
#define REFQL_DECIMAL_H

#include <algorithm>
#include <array>
#include <charconv>
#include <compare>
#include <concepts>
#include <cstdint>
#include <limits>
#include <numeric>
#include <string_view>
#include <utility>
#include <refql/detail/integer.hpp>
#include <refql/error.hpp>

namespace refql {

enum class rounding : unsigned char { exact, toward_zero, floor, ceil, half_away_from_zero, half_even };

namespace detail {

constexpr std::uint64_t magnitude(std::int64_t n)
{
    return n < 0 ? 0 - std::uint64_t(n) : std::uint64_t(n);
}

inline constexpr auto powers = [] {
    std::array<std::uint64_t, 19> values{1};
    for (unsigned i = 1; i < values.size(); ++i) values[i] = 10 * values[i - 1];
    return values;
}();

inline constexpr auto negative_limit = std::uint64_t{1} << 63;

// Only used for intermediates. At most 38 digits for products and sums,
// 57 for a scaled dividend or a trial quotient times a scaled divisor.
// Nine decimal digits per limb leave room for product and carry in uint64_t.
struct decimal_magnitude
{
    static constexpr unsigned base = 1'000'000'000;
    std::array<std::uint32_t, 7> digits{};

    constexpr explicit decimal_magnitude(std::uint64_t v = 0)
    {
        for (auto i = digits.rbegin(); v; ++i, v /= base) *i = v % base;
    }

    constexpr auto operator<=>(const decimal_magnitude&) const = default;

    constexpr decimal_magnitude times(std::uint64_t n) const
    {
        decimal_magnitude result;
        for (int end = 6; n; n /= base, --end) {
            std::uint64_t carry = 0;
            for (int i = end, j = 6; i >= 0; --i, --j) {
                carry += digits[j] * (n % base) + result.digits[i];
                result.digits[i] = carry % base;
                carry /= base;
            }
        }
        return result;
    }

    constexpr decimal_magnitude scaled(unsigned scale) const
    {
        if (scale <= 18) return times(powers[scale]);
        return times(powers[18]).times(powers.at(scale - 18));
    }

    // Subtraction is only called with the larger magnitude on the left.
    constexpr void accumulate(const decimal_magnitude& rhs, bool subtract)
    {
        std::int64_t carry = 0;
        for (int i = 6; i >= 0; --i) {
            carry += digits[i] + (subtract ? -std::int64_t(rhs.digits[i]) : std::int64_t(rhs.digits[i]));
            auto next = (carry >= base) - (carry < 0);
            digits[i] = carry - next * std::int64_t(base);
            carry = next;
        }
    }

    constexpr std::uint64_t low() const
    {
        return (std::uint64_t(digits[4]) * base + digits[5]) * base + digits[6];
    }
};

struct decimal_total
{
    decimal_magnitude amount;
    bool negative = false;

    constexpr void add(decimal_magnitude operand, bool minus)
    {
        if (minus != negative && operand > amount) {
            std::swap(operand, amount);
            std::swap(minus, negative);
        }
        amount.accumulate(operand, negative != minus);
    }
};

struct decimal_result
{
    std::int64_t value{};
    const char* failure{};
};

constexpr decimal_result rounded(std::uint64_t q, bool negative, bool remainder, int half, rounding mode)
{
    if (mode > rounding::half_even) return {0, "invalid rounding mode"};
    if (remainder) {
        if (mode == rounding::exact) return {0, "inexact decimal conversion"};
        if ((mode == rounding::floor && negative) || (mode == rounding::ceil && !negative)
            || (mode == rounding::half_away_from_zero && half >= 0)
            || (mode == rounding::half_even && (half > 0 || (half == 0 && q % 2)))) ++q;
    }
    if (q > negative_limit - !negative) return {0, "decimal overflow"};
    if (q == negative_limit) return {std::numeric_limits<std::int64_t>::min()};
    return {negative ? -std::int64_t(q) : std::int64_t(q)};
}

constexpr decimal_result decimal_ratio(decimal_total v, decimal_magnitude divisor, rounding mode)
{
    if (divisor == decimal_magnitude{}) return {0, "decimal division by zero"};
    std::uint64_t q = 0;
    if (divisor == decimal_magnitude{1}) {
        if (v.amount > decimal_magnitude{negative_limit}) return {0, "decimal overflow"};
        q = v.amount.low();
    } else {
        // Upper bound is exclusive. This also handles INT64_MIN / -1.
        auto end = negative_limit + 1;
        if (v.amount >= divisor.times(end)) return {0, "decimal overflow"};
        while (q + 1 < end) {
            auto mid = std::midpoint(q, end);
            if (divisor.times(mid) <= v.amount) q = mid;
            else end = mid;
        }
        v.amount.accumulate(divisor.times(q), true);
        auto twice = v.amount.times(2);
        return rounded(q, v.negative, twice != decimal_magnitude{}, (twice > divisor) - (twice < divisor), mode);
    }
    return rounded(q, v.negative, false, 0, mode);
}

enum class decimal_op { add, subtract, multiply, divide, rescale };

constexpr decimal_result decimal_eval(decimal_op op, std::int64_t a, unsigned sa, std::int64_t b,
                                       unsigned sb, unsigned scale, rounding mode)
{
    if (sa > 18 || sb > 18 || scale > 18) return {0, "invalid decimal scale"};
    auto x = magnitude(a), y = magnitude(b);
    if (op == decimal_op::add || op == decimal_op::subtract) {
        if (scale != std::max(sa, sb)) return {0, "invalid sum scale"};
        decimal_total total{decimal_magnitude{x}.scaled(scale - sa), a < 0};
        total.add(decimal_magnitude{y}.scaled(scale - sb), (b < 0) != (op == decimal_op::subtract));
        return decimal_ratio(total, decimal_magnitude{1}, mode);
    }
    bool divide = op == decimal_op::divide;
    if (op == decimal_op::rescale) { y = 1; sb = 0; b = 1; }
    if (divide && !y) return {0, "decimal division by zero"};
    int shift = int(scale) - int(sa) + (divide ? int(sb) : -int(sb));
    bool negative = (a < 0) != (b < 0);
    // Common amounts and rates fit directly, including the rounding remainder.
    auto factor = divide ? 1 : y;
    auto divisor = divide ? y : 1;
    if (shift >= -18 && shift <= 0 && (!factor || x <= negative_limit / factor)
        && divisor <= negative_limit / powers[-shift]) {
        auto n = x * factor, d = divisor * powers[-shift], r = n % d;
        return rounded(n / d, negative, r != 0, (r > d-r) - (r < d-r), mode);
    }
    auto n = decimal_magnitude{x}.times(factor).scaled(std::max(0, shift));
    auto d = decimal_magnitude{divisor}.scaled(std::max(0, -shift));
    return decimal_ratio({n, negative}, d, mode);
}

inline auto decimal_error(const char* message)
{
    return refql::unexpected(error{-1, -1, message, "decimal"});
}

template<unsigned Scale, class Currency> requires (Scale <= 18)
class fixed_point
{
public:
    // Structural for reflected default constants. Every bit pattern is valid.
    std::int64_t value_{};
    constexpr fixed_point() = default;
    using currency = Currency;
    static constexpr unsigned scale = Scale;
    constexpr auto operator<=>(const fixed_point&) const = default;

    template<std::signed_integral I> requires (sizeof(I) <= sizeof(std::int64_t))
    static constexpr fixed_point from_raw(I n)
    {
        fixed_point v;
        v.value_ = n;
        return v;
    }
    template<std::signed_integral I> requires (sizeof(I) <= sizeof(std::int64_t) && !std::is_void_v<Currency>)
    static constexpr fixed_point from_minor(I n)
    { return from_raw(n); }
    constexpr std::int64_t raw() const { return value_; }
    constexpr std::int64_t minor() const requires (!std::is_void_v<Currency>) { return value_; }

    static result<fixed_point> parse(std::string_view text)
    {
        const bool negative = text.starts_with('-');
        if (negative || text.starts_with('+')) text.remove_prefix(1);
        auto point = text.find('.');
        auto whole = text.substr(0, point);
        auto fraction = point == text.npos ? std::string_view{} : text.substr(point + 1);
        auto read = [](std::string_view s, std::uint64_t& value) {
            if (s.empty()) return false;
            auto [last, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
            return ec == std::errc{} && last == s.data() + s.size();
        };
        std::uint64_t integer{}, part{};
        if (!read(whole, integer) || (point != text.npos && fraction.empty()))
            return decimal_error("invalid decimal");
        while (fraction.size() > Scale && fraction.back() == '0') fraction.remove_suffix(1);
        if (fraction.size() > Scale || (!fraction.empty() && !read(fraction, part)))
            return decimal_error("invalid or inexact fraction");
        part *= powers[Scale - fraction.size()];
        if (integer > (negative_limit - !negative - part) / powers[Scale])
            return decimal_error("decimal overflow");
        return from_raw(rounded(integer * powers[Scale] + part, negative, false, 0, rounding::exact).value);
    }

    std::string to_string() const
    {
        auto text = std::to_string(magnitude(value_));
        if constexpr (Scale) {
            if (text.size() <= Scale) text.insert(0, Scale + 1 - text.size(), '0');
            text.insert(text.size() - Scale, 1, '.');
        }
        if (value_ < 0) text.insert(0, 1, '-');
        return text;
    }
};

template<class T>
concept decimal_value = requires { typename T::currency; } && std::same_as<T, fixed_point<T::scale, typename T::currency>>;

template<class T>
concept decimal_factor = decimal_value<T> || (integer_value<T> && std::signed_integral<T> && sizeof(T) <= 8);

template<class T> struct decimal_traits { using currency = void; static constexpr unsigned scale = 0; };
template<decimal_value T> struct decimal_traits<T>
{
    using currency = typename T::currency;
    static constexpr unsigned scale = T::scale;
};
template<class T> using currency_of = typename decimal_traits<T>::currency;
template<class T> inline constexpr bool monetary = !std::is_void_v<currency_of<T>>;
template<class T> constexpr auto coefficient(T v)
{
    if constexpr (decimal_value<T>) return v.raw();
    else return v;
}

template<decimal_op Op, class L, class R>
concept decimal_pair = decimal_factor<L> && decimal_factor<R> && (decimal_value<L> || decimal_value<R>) &&
    ((Op == decimal_op::multiply && (!monetary<L> || !monetary<R>))
     || (Op == decimal_op::divide && decimal_value<L> && (!monetary<R> || std::same_as<currency_of<L>, currency_of<R>>))
     || ((Op == decimal_op::add || Op == decimal_op::subtract) && decimal_value<L> && decimal_value<R>
         && std::same_as<currency_of<L>, currency_of<R>>));

template<decimal_op Op, unsigned S, class L, class R>
using decimal_output = fixed_point<S, std::conditional_t<Op == decimal_op::divide && monetary<R>, void,
    std::conditional_t<monetary<L>, currency_of<L>, currency_of<R>>>>;

template<decimal_op Op, unsigned S, class L, class R>
auto evaluate(L a, R b, rounding mode) -> result<decimal_output<Op, S, L, R>>
{
    auto r = decimal_eval(Op, coefficient(a), decimal_traits<L>::scale, coefficient(b), decimal_traits<R>::scale, S, mode);
    if (r.failure) return decimal_error(r.failure);
    return decimal_output<Op, S, L, R>::from_raw(r.value);
}

} // namespace detail

template<unsigned Scale> using decimal = detail::fixed_point<Scale, void>;
template<class Currency, unsigned Scale> requires (!std::is_void_v<Currency>)
using money = detail::fixed_point<Scale, Currency>;

template<unsigned S, detail::decimal_value T> requires (S <= 18)
auto rescale(T v, rounding mode = rounding::exact)
{ return detail::evaluate<detail::decimal_op::rescale, S>(v, 1, mode); }

template<unsigned S, class L, class R> requires (S <= 18 && detail::decimal_pair<detail::decimal_op::multiply, L, R>)
auto multiply(L a, R b, rounding mode = rounding::exact)
{ return detail::evaluate<detail::decimal_op::multiply, S>(a, b, mode); }

template<unsigned S, class L, class R> requires (S <= 18 && detail::decimal_pair<detail::decimal_op::divide, L, R>)
auto divide(L a, R b, rounding mode = rounding::exact)
{ return detail::evaluate<detail::decimal_op::divide, S>(a, b, mode); }

template<class L, class R> requires detail::decimal_pair<detail::decimal_op::add, L, R>
auto add(L a, R b)
{ return detail::evaluate<detail::decimal_op::add, std::max(L::scale, R::scale)>(a, b, rounding::exact); }

template<class L, class R> requires detail::decimal_pair<detail::decimal_op::subtract, L, R>
auto subtract(L a, R b)
{ return detail::evaluate<detail::decimal_op::subtract, std::max(L::scale, R::scale)>(a, b, rounding::exact); }

} // namespace refql

#endif // REFQL_DECIMAL_H
