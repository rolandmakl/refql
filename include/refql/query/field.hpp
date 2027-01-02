#ifndef REFQL_FIELD_H
#define REFQL_FIELD_H

#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

#include <refql/query/dynamic_predicate.hpp>
#include <refql/reflection/entity.hpp>

namespace refql {

namespace detail {

inline std::string literal_pattern(std::string_view text, bool leading, bool trailing)
{
    std::string pattern;
    pattern.reserve(text.size() + 2);
    if (leading)
        pattern += '%';
    for (char c : text) {
        if (c == '%' || c == '_' || c == '!')
            pattern += '!';
        pattern += c;
    }
    if (trailing)
        pattern += '%';
    return pattern;
}

template<class T, class Role, std::size_t Index, sort_direction Direction>
struct ordering
{
    using owner_type = T;
    using role_type = Role;
    template<class Scope> requires in_scope<ordering, Scope>
        && (allowed_column<Scope>({Scope::template source_index<T, Role>(), Index}))
    static consteval sort_term term()
    {
        return {{Scope::template source_index<T, Role>(), Index}, Direction};
    }
};

} // namespace detail

template<std::meta::info Member, class Role = detail::unqualified>
    requires detail::persisted_field<Member>
struct field_expression
{
    using owner_type = detail::member_owner<Member>;
    using role_type = Role;
    static constexpr auto member = Member;
    using member_type = [:std::meta::type_of(Member):];
    using value_type = typename detail::unwrap_optional<member_type>::type;
    static constexpr std::size_t index = detail::column_index<owner_type, Member>();
    // SQL JSON has no portable equality or ordering. Compare a typed
    // scalar extracted from the document instead.
    static constexpr bool comparable = !detail::json_document<value_type>;

    template<class V> requires comparable && detail::compatible_operand<value_type, V>
    constexpr auto operator==(V&& value) const { return compare<expression_op::equal>(std::forward<V>(value)); }

    template<class V> requires comparable && detail::compatible_operand<value_type, V>
    constexpr auto operator!=(V&& value) const { return compare<expression_op::not_equal>(std::forward<V>(value)); }

    template<class V> requires comparable && detail::compatible_operand<value_type, V>
    constexpr auto operator<(V&& value) const { return compare<expression_op::less>(std::forward<V>(value)); }

    template<class V> requires comparable && detail::compatible_operand<value_type, V>
    constexpr auto operator<=(V&& value) const { return compare<expression_op::less_equal>(std::forward<V>(value)); }

    template<class V> requires comparable && detail::compatible_operand<value_type, V>
    constexpr auto operator>(V&& value) const { return compare<expression_op::greater>(std::forward<V>(value)); }

    template<class V> requires comparable && detail::compatible_operand<value_type, V>
    constexpr auto operator>=(V&& value) const { return compare<expression_op::greater_equal>(std::forward<V>(value)); }

    template<std::meta::info Other, class R>
        requires comparable && std::same_as<value_type, typename field_expression<Other, R>::value_type>
    constexpr auto operator==(field_expression<Other, R>) const
    {
        return detail::column_comparison<field_expression, field_expression<Other, R>, expression_op::equal>{};
    }

    template<std::meta::info Other, class R>
        requires comparable && std::same_as<value_type, typename field_expression<Other, R>::value_type>
    constexpr auto operator!=(field_expression<Other, R>) const
    {
        return detail::column_comparison<field_expression, field_expression<Other, R>, expression_op::not_equal>{};
    }

    template<std::meta::info Other, class R>
        requires comparable && std::same_as<value_type, typename field_expression<Other, R>::value_type>
    constexpr auto operator<(field_expression<Other, R>) const
    {
        return detail::column_comparison<field_expression, field_expression<Other, R>, expression_op::less>{};
    }

    template<std::meta::info Other, class R>
        requires comparable && std::same_as<value_type, typename field_expression<Other, R>::value_type>
    constexpr auto operator<=(field_expression<Other, R>) const
    {
        return detail::column_comparison<field_expression, field_expression<Other, R>, expression_op::less_equal>{};
    }

    template<std::meta::info Other, class R>
        requires comparable && std::same_as<value_type, typename field_expression<Other, R>::value_type>
    constexpr auto operator>(field_expression<Other, R>) const
    {
        return detail::column_comparison<field_expression, field_expression<Other, R>, expression_op::greater>{};
    }

    template<std::meta::info Other, class R>
        requires comparable && std::same_as<value_type, typename field_expression<Other, R>::value_type>
    constexpr auto operator>=(field_expression<Other, R>) const
    {
        return detail::column_comparison<field_expression, field_expression<Other, R>, expression_op::greater_equal>{};
    }

    template<class A, class B>
        requires comparable && detail::compatible_operand<value_type, A> && detail::compatible_operand<value_type, B>
    auto between(A&& low, B&& high) const
    {
        return (*this >= std::forward<A>(low)) && (*this <= std::forward<B>(high));
    }

    template<class V> requires std::same_as<value_type, std::string> && detail::compatible_operand<value_type, V>
    auto like(V&& pattern) const { return compare<expression_op::like>(std::forward<V>(pattern)); }

    template<class V> requires std::same_as<value_type, std::string> && detail::compatible_operand<value_type, V>
    auto starts_with(V&& text) const
    {
        return like(detail::literal_pattern(detail::own_operand<std::string>(std::forward<V>(text)), false, true));
    }

    template<class V> requires std::same_as<value_type, std::string> && detail::compatible_operand<value_type, V>
    auto ends_with(V&& text) const
    {
        return like(detail::literal_pattern(detail::own_operand<std::string>(std::forward<V>(text)), true, false));
    }

    template<class V> requires std::same_as<value_type, std::string> && detail::compatible_operand<value_type, V>
    auto contains(V&& text) const
    {
        return like(detail::literal_pattern(detail::own_operand<std::string>(std::forward<V>(text)), true, true));
    }

    // A qualified field may belong to a LEFT JOIN. Check the actual source
    // nullability when the predicate is attached to a query.
    static constexpr bool nullable_candidate = detail::is_optional<member_type>
        || !std::same_as<Role, detail::unqualified>;

    constexpr auto is_null() const requires nullable_candidate
    {
        return detail::comparison<owner_type, Role, index, expression_op::is_null>{};
    }

    constexpr auto is_not_null() const requires nullable_candidate
    {
        return detail::comparison<owner_type, Role, index, expression_op::is_not_null>{};
    }

    constexpr auto operator==(std::nullopt_t) const requires nullable_candidate
    {
        return is_null();
    }

    constexpr auto operator!=(std::nullopt_t) const requires nullable_candidate
    {
        return is_not_null();
    }

    template<detail::operand_range<value_type> R>
    auto in(R&& values) const requires comparable
    {
        return dynamic_predicate<owner_type, Role>::template membership<index>(std::forward<R>(values));
    }

    template<class V = value_type> requires comparable && detail::compatible_operand<value_type, const V&>
    auto in(std::initializer_list<V> values) const
    {
        return dynamic_predicate<owner_type, Role>::template membership<index>(values);
    }

    auto in(std::initializer_list<detail::text_array> values) const
        requires std::same_as<value_type, std::string>
    {
        return in(values | std::views::transform(&detail::text_array::view));
    }

    constexpr auto ascending() const requires comparable
    {
        return detail::ordering<owner_type, Role, index, sort_direction::ascending>{};
    }

    constexpr auto descending() const requires comparable
    {
        return detail::ordering<owner_type, Role, index, sort_direction::descending>{};
    }

private:
    template<expression_op Op, class V>
    static constexpr auto compare(V&& value)
    {
        return detail::comparison<owner_type, Role, index, Op, value_type>{
            {}, detail::own_operand<value_type>(std::forward<V>(value))};
    }
};

template<std::meta::info Member>
    requires detail::persisted_field<Member>
inline constexpr field_expression<Member> field{};

template<std::meta::info Member, class Role>
consteval std::string_view sql_name_of(field_expression<Member, Role>)
{
    return sql_name_of(Member);
}

namespace detail {

template<class Scope, column_ref Column>
struct scoped_field
{
    using source = Scope::template source_at<Column.source_index>;
    static constexpr auto member = entity_descriptor<typename source::entity_type>::members[Column.field_index];
    using type = field_expression<member, typename source::role_type>;
};

template<class Scope, class Field>
consteval column_ref projected_column()
{
    return Scope::template resolve<Field::member, typename Field::role_type>();
}

template<class Scope, class Field>
using projected_type = std::conditional_t<Scope::nullability[projected_column<Scope, Field>().source_index],
                                          std::optional<typename Field::value_type>, typename Field::member_type>;

} // namespace detail
} // namespace refql

#endif // REFQL_FIELD_H
