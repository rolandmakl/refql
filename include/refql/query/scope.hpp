#ifndef REFQL_SCOPE_H
#define REFQL_SCOPE_H

#include <array>
#include <concepts>
#include <tuple>
#include <type_traits>

#include <refql/query/description.hpp>
#include <refql/reflection/relationship.hpp>

namespace refql {

template<reflected_record T, class Role = void>
struct source_token;

template<reflected_record T, class Role = void, bool Nullable = false>
struct source_info
{
    using entity_type = T;
    using role_type = Role;
    using source_type = source_token<T, Role>;
    static constexpr bool nullable = Nullable;
};

namespace detail {

// Distinguish an unqualified field from an explicitly named default source.
struct unqualified {};

// Identity follows the definition across aliases. It is never used as SQL text.
template<class Record, class Tag>
inline constexpr char cte_identity = 0;

template<class Record, class Tag, class Alias = void>
struct cte_role
{
    static constexpr auto identity = &cte_identity<Record, Tag>;
};

template<class Role>
inline constexpr const void* cte_id = nullptr;

template<class T, class Tag, class Alias>
inline constexpr const void* cte_id<cte_role<T, Tag, Alias>> = cte_role<T, Tag, Alias>::identity;

struct shape_only {};

template<class Source, class DB>
auto describe_source(DB& db)
{
    using T = typename Source::entity_type;
    constexpr auto id = cte_id<typename Source::role_type>;
    if constexpr (id != nullptr || std::same_as<DB, shape_only>)
        return source_description{entity_descriptor<T>::metadata, id};
    else
        return source_description{describe_table(db, std::type_identity<T>{})};
}

template<class L, class R>
concept same_source = std::same_as<typename L::owner_type, typename R::owner_type>
    && (std::same_as<typename L::role_type, typename R::role_type>
        || std::same_as<typename L::role_type, unqualified>
        || std::same_as<typename R::role_type, unqualified>);

template<class L, class R>
using combined_role = std::conditional_t<std::same_as<typename L::role_type, unqualified>,
                                         typename R::role_type, typename L::role_type>;

} // namespace detail

template<class... Sources>
    requires (sizeof...(Sources) > 0)
struct query_scope
{
private:
    template<class Needle, class... Types>
    static consteval std::size_t count()
    {
        return (std::size_t{0} + ... + std::same_as<Needle, Types>);
    }

    template<class Needle, class... Types>
    static consteval std::size_t position()
    {
        static_assert(count<Needle, Types...>() == 1);
        constexpr std::array matches{std::same_as<Needle, Types>...};
        std::size_t index = 0;
        while (!matches[index])
            ++index;
        return index;
    }

public:
    template<class Source, bool Nullable>
    using append = query_scope<Sources..., source_info<typename Source::entity_type,
                                                      typename Source::role_type, Nullable>>;

    static constexpr std::array nullability{Sources::nullable...};
    static constexpr std::size_t size = sizeof...(Sources);
    static constexpr std::array sources{
        source_description{entity_descriptor<typename Sources::entity_type>::metadata,
                           detail::cte_id<typename Sources::role_type>}...};

    template<std::size_t Index>
    using source_at = std::tuple_element_t<Index, std::tuple<Sources...>>;

    // Runtime selections use one alternative per persisted column in source
    // order. Keep the two coordinates for the backend and repeated roles.
    static constexpr auto columns = [] consteval {
        constexpr auto count = (entity_descriptor<typename Sources::entity_type>::members.size() + ...);
        std::array<column_ref, count> result{};
        std::size_t index = 0;
        for (std::size_t i = 0; i < size; ++i)
            for (std::size_t j = 0; j < sources[i].table.columns.size(); ++j)
                result[index++] = {i, j};
        return result;
    }();

    static constexpr std::size_t position_of(column_ref column)
    {
        static constexpr auto offsets = [] consteval {
            std::array<std::size_t, size> result{};
            for (std::size_t i = 1; i < size; ++i)
                result[i] = result[i - 1] + sources[i - 1].table.columns.size();
            return result;
        }();
        return offsets[column.source_index] + column.field_index;
    }

    // The executing backend supplies its own table descriptors through ADL.
    static auto describe_sources(auto& db)
    {
        return std::array{detail::describe_source<Sources>(db)...};
    }

    template<class Source>
    static consteval bool contains()
    {
        return count<std::remove_cvref_t<Source>, typename Sources::source_type...>() == 1;
    }

    static_assert((contains<typename Sources::source_type>() && ...),
                  "refql: repeated source requires a distinct role");

    template<class Source> requires (contains<Source>())
    static consteval std::size_t index_of()
    {
        return position<std::remove_cvref_t<Source>, typename Sources::source_type...>();
    }

    template<class Source> requires (contains<Source>())
    static consteval bool nullable()
    {
        return nullability[index_of<Source>()];
    }

    template<class T, class Role>
    static consteval bool accepts()
    {
        if constexpr (std::same_as<Role, detail::unqualified>)
            return count<T, typename Sources::entity_type...>() == 1;
        else
            return contains<source_token<T, Role>>();
    }

    template<class T, class Role> requires (accepts<T, Role>())
    static consteval std::size_t source_index()
    {
        if constexpr (std::same_as<Role, detail::unqualified>)
            return position<T, typename Sources::entity_type...>();
        else
            return index_of<source_token<T, Role>>();
    }

    template<std::meta::info Member, class Role = detail::unqualified>
        requires detail::persisted_field<Member>
              && (accepts<detail::member_owner<Member>, Role>())
    static consteval column_ref resolve()
    {
        using T = detail::member_owner<Member>;
        return {source_index<T, Role>(), detail::column_index<T, Member>()};
    }
};

namespace detail {

template<class T, class Role>
using single_scope = query_scope<source_info<T, Role>>;

template<class Expression, class Scope>
concept in_scope = Scope::template accepts<typename Expression::owner_type,
                                          typename Expression::role_type>();

} // namespace detail
} // namespace refql

#endif // REFQL_SCOPE_H
