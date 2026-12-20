#include <refql/policy.hpp>

#include <memory>

namespace fixture {

using refql::operator|;

struct method {};
struct ordered { using policy_category = method; };
struct unordered { using policy_category = method; };
struct width { using policy_category = width; int value; };
struct offset { using policy_category = offset; int value; };
struct limit { using policy_category = limit; int value; };
struct payload { using policy_category = payload; std::unique_ptr<int> value; };

} // namespace fixture

template<class L, class R>
concept composable = requires(L left, R right) { left | right; };

template<class Set, class Option>
concept readable = requires(const Set& set) { set.template get<Option>(); };

namespace {

using namespace fixture;

static_assert(!composable<refql::batch_size, refql::batch_size>);
static_assert(!composable<refql::without_keys_t, refql::without_keys_t>);
static_assert((refql::without_keys | refql::batch_size{256}).get<refql::batch_size>().rows == 256);

constexpr auto method_options = ordered{} | width{32};
constexpr auto bounds = offset{4} | limit{9};
constexpr auto all = method_options | bounds;
static_assert(std::same_as<decltype(all), const refql::policy_set<ordered, width, offset, limit>>);
static_assert(decltype(all)::contains<ordered> && !decltype(all)::contains<unordered>);
static_assert(all.get<width>().value == 32 && all.get<limit>().value == 9);
static_assert((method_options | offset{2}).get<offset>().value == 2);
static_assert((limit{7} | method_options).get<width>().value == 32);
static_assert((bounds | method_options).get<offset>().value == 4);
static_assert(!readable<decltype(all), unordered>);
static_assert(!composable<ordered, int> && !composable<int, ordered>);
static_assert(!composable<width, width> && !composable<ordered, unordered>);
static_assert(!composable<decltype(method_options), unordered>);
static_assert(!composable<width, decltype(method_options)>);
static_assert(!composable<decltype(method_options), refql::policy_set<limit, unordered>>);

} // namespace

int main()
{
    auto input = payload{std::make_unique<int>(18)};
    auto options = std::move(input) | ordered{};
    auto result = std::move(options) | bounds;
    return !input.value && *result.get<payload>().value == 18 ? 0 : 1;
}
