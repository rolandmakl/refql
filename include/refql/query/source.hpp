#ifndef REFQL_SOURCE_H
#define REFQL_SOURCE_H

#include <refql/query/field.hpp>

namespace refql {

// The role is a C++ identity. Backend aliases never depend on its spelling.
template<reflected_record T, class Role>
struct source_token
{
    using entity_type = T;
    using role_type = Role;

    template<std::meta::info First, std::meta::info... Rest>
        requires detail::member_of<T, First> && (detail::member_of<T, Rest> && ...)
    [[nodiscard]] constexpr auto relationship() const
    {
        if constexpr (sizeof...(Rest) == 0)
            return column<First>();
        else
            return detail::relationship_group_token<Role, First, Rest...>{};
    }

    template<std::meta::info Member> requires detail::member_of<T, Member>
    [[nodiscard]] constexpr auto column() const
    {
        return field_expression<Member, Role>{};
    }
};

template<reflected_record T, class Role = void>
inline constexpr source_token<T, Role> source{};

} // namespace refql

#endif // REFQL_SOURCE_H
