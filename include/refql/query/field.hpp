#pragma once

#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

#include <refql/query/dynamic_predicate.hpp>
#include <refql/reflection/entity.hpp>

namespace refql {

namespace detail {

template<std::meta::info Member>
concept persisted_field = std::meta::is_nonstatic_data_member(Member)
                       && !annotation<transient>(Member);

template<class T, std::meta::info Member>
consteval std::size_t column_index()
{
    std::size_t i = 0;
    for (auto field : entity_descriptor<T>::members) {
        if (field == Member)
            return i;
        ++i;
    }
    throw "refql: query field must be a persisted member";
}

template<class T, std::size_t Index, sort_direction Direction>
struct ordering
{
    using owner_type = T;
    static constexpr sort_term term{Index, Direction};
};

} // namespace detail

template<std::meta::info Member>
    requires detail::persisted_field<Member>
struct field_expression
{
    using owner_type = [:std::meta::parent_of(Member):];
    using member_type = [:std::meta::type_of(Member):];
    using value_type = typename detail::unwrap_optional<member_type>::type;
    static constexpr auto index = detail::column_index<owner_type, Member>();

    template<class V> requires detail::compatible_operand<value_type, V>
    auto operator==(V&& value) const { return compare<expression_op::equal>(std::forward<V>(value)); }

    template<class V> requires detail::compatible_operand<value_type, V>
    auto operator!=(V&& value) const { return compare<expression_op::not_equal>(std::forward<V>(value)); }

    template<class V> requires detail::compatible_operand<value_type, V>
    auto operator<(V&& value) const { return compare<expression_op::less>(std::forward<V>(value)); }

    template<class V> requires detail::compatible_operand<value_type, V>
    auto operator<=(V&& value) const { return compare<expression_op::less_equal>(std::forward<V>(value)); }

    template<class V> requires detail::compatible_operand<value_type, V>
    auto operator>(V&& value) const { return compare<expression_op::greater>(std::forward<V>(value)); }

    template<class V> requires detail::compatible_operand<value_type, V>
    auto operator>=(V&& value) const { return compare<expression_op::greater_equal>(std::forward<V>(value)); }

    constexpr auto is_null() const requires detail::is_optional<member_type>
    {
        return detail::comparison<owner_type, index, expression_op::is_null>{};
    }

    constexpr auto is_not_null() const requires detail::is_optional<member_type>
    {
        return detail::comparison<owner_type, index, expression_op::is_not_null>{};
    }

    constexpr auto operator==(std::nullopt_t) const requires detail::is_optional<member_type>
    {
        return is_null();
    }

    constexpr auto operator!=(std::nullopt_t) const requires detail::is_optional<member_type>
    {
        return is_not_null();
    }

    template<detail::operand_range<value_type> R>
    auto in(R&& values) const
    {
        return dynamic_predicate<owner_type>::template membership<index>(std::forward<R>(values));
    }

    template<class V = value_type> requires detail::compatible_operand<value_type, const V&>
    auto in(std::initializer_list<V> values) const
    {
        return dynamic_predicate<owner_type>::template membership<index>(values);
    }

    auto in(std::initializer_list<detail::text_array> values) const
        requires std::same_as<value_type, std::string>
    {
        return in(values | std::views::transform(&detail::text_array::view));
    }

    constexpr auto ascending() const
    {
        return detail::ordering<owner_type, index, sort_direction::ascending>{};
    }

    constexpr auto descending() const
    {
        return detail::ordering<owner_type, index, sort_direction::descending>{};
    }

private:
    template<expression_op Op, class V>
    static auto compare(V&& value)
    {
        return detail::comparison<owner_type, index, Op, value_type>{
            {}, detail::own_operand<value_type>(std::forward<V>(value))};
    }
};

template<std::meta::info Member>
    requires detail::persisted_field<Member>
inline constexpr field_expression<Member> field{};

} // namespace refql
