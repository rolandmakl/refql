#pragma once

#include <array>
#include <cstdint>
#include <limits>

#include <refql/query/projection.hpp>

namespace refql {

namespace detail {

struct unfiltered
{
    static constexpr void describe(std::vector<expression_node>&, std::size_t&) {}
    template<class Visitor>
    void visit(Visitor&) const {}
};

template<class P>
consteval auto predicate_nodes()
{
    std::vector<expression_node> nodes;
    std::size_t slot = 0;
    P::describe(nodes, slot);
    return nodes;
}

template<class Order, class T>
concept order_for = std::same_as<typename Order::owner_type, T>
    && requires { { Order::term } -> std::convertible_to<sort_term>; };

template<class I>
concept page_integer = std::integral<I> && !std::same_as<I, bool>;

// Invalid counts survive construction as an error marker. Execution checks
// them before dispatch, so SQLite's negative-limit convention cannot leak in.
template<page_integer I>
constexpr std::int64_t page_count(I n)
{
    if constexpr (std::signed_integral<I>) {
        if (n < 0)
            return -1;
    }
    if constexpr (std::numeric_limits<I>::digits > std::numeric_limits<std::int64_t>::digits) {
        if (n > std::numeric_limits<std::int64_t>::max())
            return -1;
    }
    return static_cast<std::int64_t>(n);
}

} // namespace detail

template<reflected_record T>
class dynamic_select_query;

template<reflected_record T, class P = detail::unfiltered, bool Limit = false,
         bool Offset = false, class... Order>
    requires (std::same_as<P, detail::unfiltered>
              || (detail::predicate<P> && std::same_as<typename P::owner_type, T>))
          && (detail::order_for<Order, T> && ...)
struct select_query : detail::projectable<T>
{
    [[no_unique_address]] P predicate;
    std::int64_t limit_count = 0;
    std::int64_t offset_count = 0;

    static constexpr auto nodes = std::define_static_array(detail::predicate_nodes<P>());
    static constexpr std::array<sort_term, sizeof...(Order)> ordering{Order::term...};
    static constexpr select_description description{nodes, ordering, Limit, Offset};

    [[nodiscard]] auto dynamic(this auto self)
    {
        return dynamic_select_query<T>(std::move(self));
    }

    [[nodiscard]] auto where(this auto self, dynamic_predicate<T> next)
    {
        return std::move(self).dynamic().where(std::move(next));
    }

    template<detail::predicate Next>
        requires std::same_as<typename Next::owner_type, T>
    [[nodiscard]] auto where(this auto self, Next next)
    {
        if constexpr (std::same_as<P, detail::unfiltered>) {
            return select_query<T, Next, Limit, Offset, Order...>{
                {}, std::move(next), self.limit_count, self.offset_count};
        } else {
            auto combined = std::move(self.predicate) && std::move(next);
            return select_query<T, decltype(combined), Limit, Offset, Order...>{
                {}, std::move(combined), self.limit_count, self.offset_count};
        }
    }

    template<detail::order_for<T>... Next> requires (sizeof...(Next) > 0)
    [[nodiscard]] auto order_by(this auto self, Next...)
    {
        return select_query<T, P, Limit, Offset, Order..., Next...>{
            {}, std::move(self.predicate), self.limit_count, self.offset_count};
    }

    [[nodiscard]] auto limit(this auto self, detail::page_integer auto count)
    {
        return select_query<T, P, true, Offset, Order...>{
            {}, std::move(self.predicate), detail::page_count(count), self.offset_count};
    }

    [[nodiscard]] auto offset(this auto self, detail::page_integer auto count)
    {
        return select_query<T, P, Limit, true, Order...>{
            {}, std::move(self.predicate), self.limit_count, detail::page_count(count)};
    }
};

template<reflected_record T>
[[nodiscard]] constexpr auto select()
{
    return select_query<T>{};
}

} // namespace refql
