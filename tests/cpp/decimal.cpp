#include <refql/decimal.hpp>
#include <cstdlib>
#include <iostream>
#include <random>

#define CHECK(...) do { if (!(__VA_ARGS__)) { std::cerr << "decimal failure on line " << __LINE__ << '\n'; std::abort(); } } while (0)

using namespace refql;
using euros = money<struct EUR, 2>;
using cents = decimal<2>;
using integer = std::int64_t;
constexpr auto lo = std::numeric_limits<integer>::min();
constexpr auto hi = std::numeric_limits<integer>::max();
static_assert(sizeof(euros) == 8 && sizeof(decimal<18>) == 8);
static_assert(!std::is_constructible_v<cents, double>);
template<class T> concept floating_raw = requires { T::from_raw(1.0); };
static_assert(!floating_raw<euros> && !floating_raw<cents>);
static_assert(euros::from_minor(-123).minor() == -123);
static_assert(std::is_trivially_copyable_v<cents>);

template<unsigned S>
void round_trip(std::mt19937_64& rng)
{
    using D = decimal<S>;
    auto check = [](integer n) {
        auto v = D::from_raw(n);
        CHECK(D::parse(v.to_string()).value() == v);
        CHECK(rescale<S>(v).value() == v);
    };
    for (integer n : {lo, lo+1, integer{-1}, integer{}, integer{1}, hi-1, hi}) check(n);
    for (int i = 0; i < 1000; ++i) check(std::uniform_int_distribution<integer>(lo, hi)(rng));
    if constexpr (S < 18) round_trip<S+1>(rng);
}

int main(int argc, char**)
{
    // Optional arbitrary precision differential test driver.
    if (argc > 1) {
        unsigned op, sa, sb, scale, mode;
        integer a, b;
        while (std::cin >> op >> a >> sa >> b >> sb >> scale >> mode) {
            auto r = detail::decimal_eval(detail::decimal_op(op), a, sa, b, sb, scale, rounding(mode));
            if (r.failure) std::cout << "error\n";
            else std::cout << r.value << '\n';
        }
        return 0;
    }
    std::mt19937_64 rng(32);
    round_trip<0>(rng);
    for (auto text : {"", " ", "1 ", " 0", "0.", ".0", "+", "-", "-+1", "1.2.3", "1e2", "NaN", "inf",
                      "0.001", "-92233720368547758.09", "92233720368547758.08", "18446744073709551616"})
        CHECK(!cents::parse(text));
    CHECK(cents::parse("+001.2000")->raw() == 120);
    CHECK(cents::parse("-0.00")->to_string() == "0.00");
    CHECK(cents::parse("-92233720368547758.08")->raw() == lo);
    CHECK(cents::parse("92233720368547758.07")->raw() == hi);
    CHECK(!add(cents::from_raw(hi), cents::from_raw(1)));
    CHECK(!subtract(cents::from_raw(lo), cents::from_raw(1)));
    CHECK(!divide<2>(cents::from_raw(lo), -1));
    CHECK(!divide<2>(cents{}, 0));
    CHECK(!divide<2>(cents::from_raw(1), 3));
    CHECK(divide<18>(euros::from_minor(lo), euros::from_minor(lo))->raw() == 1000000000000000000);
    CHECK(multiply<18>(decimal<18>::from_raw(lo), decimal<18>::from_raw(1000000000000000000))->raw() == lo);
    CHECK(multiply<0>(decimal<18>::from_raw(hi), decimal<18>::from_raw(hi), rounding::half_even)->raw() == 85);
    CHECK(!divide<18>(decimal<0>::from_raw(hi), decimal<18>::from_raw(1)));
    CHECK(add(decimal<0>::from_raw(10), decimal<18>::from_raw(lo))->raw() == 776627963145224192);
    // Exact small rational reference. Exercise every sign and tie on both sides of zero.
    for (int n = -500; n <= 500; ++n) for (int d = 1; d <= 50; ++d) {
        auto v = cents::from_raw(n);
        int q = n / d, r = std::abs(n % d), sign = n < 0 ? -1 : 1;
        CHECK(bool(divide<2>(v, d)) == (r == 0));
        CHECK(divide<2>(v, d, rounding::toward_zero)->raw() == q);
        CHECK(divide<2>(v, d, rounding::floor)->raw() == q - (n < 0 && r));
        CHECK(divide<2>(v, d, rounding::ceil)->raw() == q + (n > 0 && r));
        CHECK(divide<2>(v, d, rounding::half_away_from_zero)->raw() == q + sign * (2*r >= d));
        CHECK(divide<2>(v, d, rounding::half_even)->raw() == q + sign * (2*r > d || (2*r == d && q%2)));
    }
}
