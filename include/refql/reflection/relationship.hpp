#ifndef REFQL_RELATIONSHIP_H
#define REFQL_RELATIONSHIP_H

#include <refql/reflection/entity.hpp>

namespace refql {

namespace detail {

template<std::meta::info Member>
concept persisted_field = std::meta::is_nonstatic_data_member(Member)
                       && !annotation<transient>(Member);

template<std::meta::info Member>
using member_owner = [:std::meta::parent_of(Member):];

template<class T, std::meta::info Member>
concept member_of = persisted_field<Member> && (std::meta::parent_of(Member) == ^^T);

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

} // namespace detail

// Keep the reflected endpoints available to the query layer. The entity
// descriptor remains responsible for validating the foreign key and actions.
template<std::meta::info Member>
    requires detail::persisted_field<Member> && (detail::link_of(Member).has_value())
struct relationship
{
    static constexpr auto source_member = Member;
    static constexpr auto target_member = detail::link_of(Member)->target;
    using source_type = detail::member_owner<source_member>;
    using target_type = detail::member_owner<target_member>;

    static constexpr auto source_column_index = detail::column_index<source_type, source_member>();
    static constexpr auto target_column_index = detail::column_index<target_type, target_member>();
    static_assert(entity_descriptor<source_type>::columns[source_column_index].reference.has_value());
    static constexpr auto metadata = *entity_descriptor<source_type>::columns[source_column_index].reference;
};

namespace detail {

template<class T, std::meta::info... Members>
consteval auto relationship_group()
{
    constexpr std::array indices{column_index<T, Members>()...};
    auto matches = [&](composite_foreign_key key) {
        if (key.size != indices.size())
            return false;
        for (std::size_t i = 0; i < indices.size(); ++i)
            if (entity_descriptor<T>::columns[indices[i]].name != key.links[i].name.text)
                return false;
        return true;
    };
    for (auto a : std::meta::annotations_of_with_type(^^T, ^^composite_foreign_key)) {
        auto fk = std::meta::extract<composite_foreign_key>(a);
        if (matches(fk)) return fk;
    }
    for (auto a : std::meta::annotations_of_with_type(^^T, ^^composite_references)) {
        auto fk = std::meta::extract<composite_references>(a).relation;
        if (matches(fk)) return fk;
    }
    throw "refql: expected a complete declared relationship in column order";
}

template<class Role, std::meta::info First, std::meta::info... Rest>
    requires (member_of<member_owner<First>, Rest> && ...)
struct relationship_group_token
{
    using source_type = member_owner<First>;
    using role_type = Role;
    static constexpr auto group = relationship_group<source_type, First, Rest...>();
    using target_type = member_owner<group.links[0].target>;
    static constexpr std::array indices{column_index<source_type, First>(), column_index<source_type, Rest>()...};
};

struct unqualified;

} // namespace detail

template<std::meta::info First, std::meta::info... Rest>
inline constexpr auto relationship_of = [] {
    if constexpr (sizeof...(Rest) == 0)
        return relationship<First>{};
    else
        return detail::relationship_group_token<detail::unqualified, First, Rest...>{};
}();

} // namespace refql

#endif // REFQL_RELATIONSHIP_H
