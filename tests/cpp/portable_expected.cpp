#include <refql/expected.hpp>
#include <refql/error.hpp>

#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#if __cplusplus > 202002L
#include <expected>
#endif

#define CHECK(expression) do { if (!(expression)) { \
    std::cerr << __FILE__ << ':' << __LINE__ << ": " #expression "\n"; std::abort(); \
} } while (false)

namespace {

using refql::expected;
using refql::unexpected;
using refql::unexpect;
using pointer = std::unique_ptr<int>;
using handle = expected<pointer, pointer>;

static_assert(std::same_as<refql::result<void>, expected<void, refql::error>>);
static_assert(!std::is_copy_constructible_v<handle> && !std::is_copy_assignable_v<handle>);
static_assert(std::is_nothrow_move_constructible_v<handle> && std::is_nothrow_move_assignable_v<handle>);
static_assert(std::is_trivially_destructible_v<expected<int, int>>);
static_assert(std::is_trivially_copy_constructible_v<expected<int, int>>);
static_assert(std::is_trivially_move_constructible_v<expected<void, int>>);
static_assert(std::same_as<decltype(*std::declval<const handle&&>()), const pointer&&>);
static_assert(std::same_as<decltype(std::declval<handle&>().value()), pointer&>);
static_assert(std::same_as<decltype(std::declval<const handle&>().error()), const pointer&>);
static_assert(std::same_as<decltype(std::declval<handle&&>().error()), pointer&&>);
static_assert(std::same_as<decltype(std::declval<expected<void, int>>().value()), void>);
static_assert(std::same_as<handle::rebind<int>, expected<int, pointer>>);
static_assert(!std::is_constructible_v<expected<void, int>, int>);
static_assert(!std::is_convertible_v<int, unexpected<int>>);
static_assert(!std::is_convertible_v<expected<int, int>, bool>);

struct immovable
{
    int n;
    constexpr explicit immovable(int n) noexcept : n(n) {}
    immovable(const immovable&) = delete;
    immovable(immovable&&) = delete;
};

struct category
{
    constexpr int operator()(int&) const { return 1; }
    constexpr int operator()(const int&) const { return 2; }
    constexpr int operator()(int&&) const { return 3; }
    constexpr int operator()(const int&&) const { return 4; }
};

template<template<class, class> class X, template<class> class U>
constexpr bool contract()
{
    using result = X<int, int>;
    result a = 0;
    result b = U<int>{7};
    if (!a || b || a == b || a.error_or(5) != 5 || b.value_or(6) != 6)
        return false;
    swap(a, b);
    if (a != U<int>{7} || b != 0 || a.error_or(2) != 7 || b.value_or(5) != 0)
        return false;
    a.emplace(6);
    b = U<int>{4};
    const auto& c = a;
    if (a.transform(category{}) != 1 || c.transform(category{}) != 2
        || std::move(a).transform(category{}) != 3 || std::move(c).transform(category{}) != 4)
        return false;
    auto increment = [](int v) -> X<long, int> { return v + 1; };
    if (a.and_then(increment) != 7L || b.and_then(increment) != U<int>{4})
        return false;
    auto recover = [](int e) -> X<int, long> { return e * 2; };
    if (b.or_else(recover) != 8 || a.or_else(recover) != 6)
        return false;
    int calls = 0;
    auto change = [&](int e) { ++calls; return static_cast<long>(e + 1); };
    if (a.transform_error(change) != 6 || b.transform_error(change) != U<long>{5} || calls != 1)
        return false;
    auto ignored = b.transform([&](int) { ++calls; });
    auto done = a.transform([&](int) { ++calls; });
    if (calls != 2 || ignored || !done || done == ignored)
        return false;
    done.value();
    *done;
    if (done.and_then([]() -> result { return 42; }) != 42 || done.transform([] { return 13; }) != 13)
        return false;
    done = ignored;
    ignored.emplace();
    swap(done, ignored);
    if (!done || ignored != U<int>{4})
        return false;
    return ignored.or_else([](int) { return X<void, long>{}; }).has_value()
        && done.transform_error(change).has_value() && calls == 2;
}

static_assert(contract<expected, unexpected>());

constexpr bool conversions()
{
    expected<int, short> zero = 0;
    expected<bool, long> flag = zero;
    if (!flag || *flag)
        return false;
    zero = unexpected{short{5}};
    flag = expected<bool, long>(zero);
    if (flag || flag.error() != 5)
        return false;
    expected<void, short> failed(unexpect, 9);
    expected<void, int> converted = failed;
    expected<int, int> n = 3;
    auto value = n.transform([](int i) { return immovable{i}; });
    auto failure = converted.transform_error([](int i) { return immovable{i}; });
    return value->n == 3 && failure.error().n == 9;
}

static_assert(conversions());

struct fault {};

// Track live objects while exercising both rollback directions. The copy
// and move constructors can throw, so the opposite alternative must be saved.
struct tracked
{
    static inline int live = 0;
    static inline bool fail = false;
    int n;
    tracked(int v, std::in_place_t) noexcept : n(v) { ++live; }
    explicit tracked(int v) : n(v)
    {
        if (fail)
            throw fault{};
        ++live;
    }
    tracked(const tracked& other) : tracked(other.n) {}
    tracked(tracked&& other) noexcept(false) : tracked(other.n) {}
    tracked& operator=(const tracked&) = default;
    tracked& operator=(tracked&&) = default;
    ~tracked() { --live; }
};

struct safe_move : tracked
{
    using tracked::tracked;
    safe_move(const safe_move&) = default;
    safe_move(safe_move&& other) noexcept : tracked(other.n, std::in_place) {}
    safe_move& operator=(const safe_move&) = default;
    safe_move& operator=(safe_move&&) = default;
};

void must_throw(auto operation)
{
    tracked::fail = true;
    try {
        operation();
        CHECK(false);
    } catch (fault) {}
    tracked::fail = false;
}

template<template<class, class> class X, auto Tag>
void exceptions()
{
    {
        X<tracked, int> a(std::in_place, 42), b(Tag, 3);
        must_throw([&] { b = a; });
        must_throw([&] { swap(a, b); });
        CHECK(a->n == 42 && b.error() == 3 && tracked::live == 1);
        b = a;
        CHECK(b->n == 42 && tracked::live == 2);
    }
    {
        X<int, tracked> a(17), b(Tag, 5);
        must_throw([&] { a = std::move(b); });
        must_throw([&] { swap(b, a); });
        CHECK(a == 17 && b.error().n == 5 && tracked::live == 1);
        swap(b, a);
        CHECK(b == 17 && a.error().n == 5);
    }
    {
        X<void, tracked> a, b(Tag, 5);
        must_throw([&] { a = b; });
        CHECK(a && b.error().n == 5 && tracked::live == 1);
        a = b;
        b.emplace();
        CHECK(b && a.error().n == 5 && tracked::live == 1);
    }
    {
        X<safe_move, int> a(std::in_place, 41), b(Tag, 1);
        must_throw([&] { b = a; });
        CHECK(a->n == 41 && b.error() == 1 && tracked::live == 1);
    }
    CHECK(tracked::live == 0);
}

void access()
{
    expected<std::vector<int>, std::string> a(std::in_place, {1, 2, 3});
    CHECK(a->size() == 3 && (*a)[1] == 2);
    a = unexpected<std::string>(std::in_place, 3, 'a');
    try {
        (void)a.value();
        CHECK(false);
    } catch (const refql::bad_expected_access<std::string>& ex) {
        CHECK(ex.error() == "aaa");
    }
    expected<void, std::vector<int>> failed(unexpect, {2, 4});
    try {
        failed.value();
        CHECK(false);
    } catch (const refql::bad_expected_access<void>&) {}
    auto first = unexpected{std::string("first")};
    auto second = unexpected{std::string("second")};
    swap(first, second);
    CHECK(first.error() == "second" && second.error() == "first");
    refql::result<int> error = unexpected{refql::error{1, 2, "message", "operation", "test", 42}};
    auto copy = error.and_then([](int) -> refql::result<void> { return {}; });
    error = 3;
    CHECK(!copy && copy.error().sqlstate == "test" && std::any_cast<int>(copy.error().details) == 42);
}

void ownership()
{
    handle a = std::make_unique<int>(21);
    handle b = unexpected{std::make_unique<int>(9)};
    auto value = std::move(a).and_then([](pointer p) -> handle { *p *= 2; return p; });
    auto failure = std::move(b).transform_error([](pointer p) { return *p + 1; });
    CHECK(**value == 42 && failure.error() == 10);
    auto recovered = std::move(failure).or_else([](int n) -> handle { return std::make_unique<int>(n); });
    CHECK(**recovered == 10);
    value = unexpected{std::make_unique<int>(7)};
    swap(value, recovered);
    CHECK(**value == 10 && *recovered.error() == 7);
    CHECK(*std::move(recovered).error_or(nullptr) == 7);
    CHECK(*std::move(value).value_or(nullptr) == 10);
}

} // namespace

int main()
{
    access();
    ownership();
    exceptions<expected, unexpect>();
#if __cplusplus > 202002L
    static_assert(contract<std::expected, std::unexpected>());
    exceptions<std::expected, std::unexpect>();
    std::cout << "sizeof(result<int>) " << sizeof(refql::result<int>)
              << ", std::expected " << sizeof(std::expected<int, refql::error>) << '\n';
#endif
}
