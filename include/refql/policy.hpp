#ifndef REFQL_POLICY_H
#define REFQL_POLICY_H

#include <concepts>
#include <cstddef>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>

namespace refql {

/// How an insert reports its result.
struct key_retrieval {};

struct without_keys_t
{
    using policy_category = key_retrieval;
};

/// Return the affected row count instead of retrieving keys.
inline constexpr without_keys_t without_keys{};

/// Maximum rows per statement. An empty value requests the backend preference.
struct batch_size
{
    using policy_category = batch_size;
    std::optional<std::size_t> rows = std::nullopt;
};

/// A category identifies one setting. Different policies can select the same setting.
template<class T>
concept policy = requires { typename T::policy_category; };

namespace detail {

template<class... Categories>
inline constexpr bool distinct_categories = true;

template<class First, class... Rest>
inline constexpr bool distinct_categories<First, Rest...> =
    (!std::same_as<First, Rest> && ...) && distinct_categories<Rest...>;

} // namespace detail

/// Owned policy values. A backend must explicitly accept the entire set.
template<policy... P>
    requires (sizeof...(P) > 0) && (std::same_as<P, std::remove_cvref_t<P>> && ...)
          && detail::distinct_categories<typename P::policy_category...>
class policy_set
{
    std::tuple<P...> values_;

public:
    constexpr explicit policy_set(P... values) : values_(std::move(values)...) {}

    template<class T>
    static constexpr bool contains = (std::same_as<T, P> || ...);

    template<class T> requires contains<T>
    constexpr const T& get() const &
    {
        return std::get<T>(values_);
    }

    template<class T> requires contains<T>
    constexpr T get() &&
    {
        return std::get<T>(std::move(values_));
    }

    template<class T>
    const T& get() const && = delete;
};

// The constrained return type rejects overlapping categories during overload
// resolution, including collisions between two previously composed sets.
template<policy L, policy R>
constexpr auto operator|(L left, R right) -> policy_set<L, R>
{
    return policy_set(std::move(left), std::move(right));
}

template<class... L, policy R>
constexpr auto operator|(policy_set<L...> left, R right) -> policy_set<L..., R>
{
    return policy_set(std::move(left).template get<L>()..., std::move(right));
}

template<policy L, class... R>
constexpr auto operator|(L left, policy_set<R...> right) -> policy_set<L, R...>
{
    return policy_set(std::move(left), std::move(right).template get<R>()...);
}

template<class... L, class... R>
constexpr auto operator|(policy_set<L...> left, policy_set<R...> right) -> policy_set<L..., R...>
{
    return policy_set(std::move(left).template get<L>()..., std::move(right).template get<R>()...);
}

} // namespace refql

#endif // REFQL_POLICY_H
