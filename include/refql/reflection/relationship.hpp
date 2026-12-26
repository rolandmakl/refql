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
    requires detail::persisted_field<Member> && (detail::annotation<foreign_key>(Member).has_value())
struct relationship
{
    static constexpr auto source_member = Member;
    static constexpr auto target_member = detail::annotation<foreign_key>(Member)->target;
    using source_type = detail::member_owner<source_member>;
    using target_type = detail::member_owner<target_member>;

    static constexpr auto source_column_index = detail::column_index<source_type, source_member>();
    static constexpr auto target_column_index = detail::column_index<target_type, target_member>();
    static_assert(entity_descriptor<source_type>::columns[source_column_index].reference.has_value());
    static constexpr auto metadata = *entity_descriptor<source_type>::columns[source_column_index].reference;
};

} // namespace refql

#endif // REFQL_RELATIONSHIP_H
