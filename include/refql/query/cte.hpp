#ifndef REFQL_CTE_H
#define REFQL_CTE_H

#include <refql/query/combination.hpp>
#include <refql/tag.hpp>

namespace refql {

namespace detail {

template<class T, class Q>
concept cte_output = read_query<Q> && std::same_as<typename Q::row_type, T>
    && (requires { output_of_t<Q>::output_names; } || std::same_as<output_of_t<Q>, record_projection<T>>);

template<class T, class Tag, read_query Q, bool Recursive = false>
struct cte_definition
{
    static constexpr auto identity = &cte_identity<T, Tag>;
    static constexpr bool recursive = Recursive;
    static constexpr auto names = [] {
        if constexpr (requires { output_of_t<Q>::output_names; })
            return output_of_t<Q>::output_names;
        else
            return entity_descriptor<T>::names;
    }();
    Q query;
};

// Keep the body on the left for result decoding, but visit definitions
// first. A definition referenced more than once still binds only once.
template<class Definition, read_query Body>
struct with_query
{
    static constexpr auto combination = combination_kind::with;
    static constexpr auto identity = Definition::identity;
    static constexpr auto names = Definition::names;
    static constexpr bool recursive = Definition::recursive;
    using scope_type = typename Body::scope_type;
    using row_type = typename Body::row_type;
    Body left;
    decltype(Definition::query) right;

    void visit(auto& bind) const
    {
        visit_read(right, bind);
        visit_read(left, bind);
    }
};

template<class T, class Tag, class Q, bool Recursive, read_query Body>
auto attach_cte(cte_definition<T, Tag, Q, Recursive> def, Body body)
{
    return with_query<decltype(def), Body>{std::move(body), std::move(def.query)};
}

template<class Def, class Next, class... Rest> requires (sizeof...(Rest) > 0)
auto attach_cte(Def def, Next next, Rest... rest)
{
    return attach_cte(std::move(def), attach_cte(std::move(next), std::move(rest)...));
}

template<read_query Q>
consteval bool bound_sources(std::vector<const void*> visible)
{
    if constexpr (compound_read<Q>) {
        using L = decltype(Q::left);
        using R = decltype(Q::right);
        if constexpr (Q::combination == combination_kind::with) {
            if (std::ranges::contains(visible, Q::identity))
                return false;
            if constexpr (Q::recursive) {
                if (!bound_sources<decltype(R::left)>(visible))
                    return false;
                visible.push_back(Q::identity);
                if (!bound_sources<decltype(R::right)>(visible))
                    return false;
            } else {
                if (!bound_sources<R>(visible))
                    return false;
                visible.push_back(Q::identity);
            }
            return bound_sources<L>(visible);
        } else {
            return bound_sources<L>(visible) && bound_sources<R>(visible);
        }
    } else {
        for (auto source : Q::scope_type::sources)
            if (source.cte && !std::ranges::contains(visible, source.cte))
                return false;
        return true;
    }
}

template<class Q, class T, class Tag>
consteval bool recursive_step()
{
    if constexpr (compound_read<Q> || grouped_scope<typename Q::scope_type>)
        return false;
    return std::ranges::count(Q::scope_type::sources, &cte_identity<T, Tag>, &source_description::cte) == 1;
}

} // namespace detail

template<reflected_record T, class Tag, class Alias>
struct source_token<T, detail::cte_role<T, Tag, Alias>>
{
    using entity_type = T;
    using role_type = detail::cte_role<T, Tag, Alias>;

    template<std::meta::info Member> requires detail::member_of<T, Member>
    [[nodiscard]] constexpr auto column() const { return field_expression<Member, role_type>{}; }

    template<class Other>
    [[nodiscard]] constexpr auto alias() const { return source_token<T, detail::cte_role<T, Tag, Other>>{}; }

    template<class Q> requires detail::cte_output<T, Q>
    [[nodiscard]] auto as(Q query) const
    {
        return detail::cte_definition<T, Tag, Q>{std::move(query)};
    }

    // Runtime fields map positionally to the declared output record.
    template<detail::read_query Q> requires detail::batch_projection<detail::output_of_t<Q>>
    [[nodiscard]] auto as(Q query) const -> result<detail::cte_definition<T, Tag, Q>>
    {
        constexpr auto layout = detail::record_types<T>();
        auto fields = detail::output_of(query).fields();
        auto invalid = [] { return refql::unexpected(error{-1, -1, "incompatible CTE projection", "with"}); };
        if (fields.size() != layout.size())
            return invalid();
        using scope = typename Q::scope_type;
        std::size_t i = 0;
        for (auto term : fields) {
            template for (constexpr auto column : scope::columns) {
                using F = typename detail::scoped_field<scope, column>::type;
                constexpr auto type = detail::column_type_of<detail::projected_type<scope, F>>;
                if (term.column == column && (type.type != layout[i].type || type.nullable != layout[i].nullable))
                    return invalid();
            }
            ++i;
        }
        return detail::cte_definition<T, Tag, Q>{std::move(query)};
    }

    template<combination_kind Kind, class L, class R>
        requires (Kind == combination_kind::union_all || Kind == combination_kind::union_distinct)
              && detail::cte_output<T, L> && detail::cte_output<T, R>
              && (detail::recursive_step<R, T, Tag>())
    [[nodiscard]] auto recursive(detail::combined_query<Kind, L, R> branches) const
    {
        return detail::cte_definition<T, Tag, decltype(branches), true>{std::move(branches)};
    }

    template<class L, class R> requires detail::set_operands<L, R> && detail::cte_output<T, L>
        && detail::cte_output<T, R> && (detail::recursive_step<R, T, Tag>())
    [[nodiscard]] auto recursive(L anchor, R step) const
    {
        return recursive(union_all(std::move(anchor), std::move(step)));
    }
};

template<reflected_record T, class Tag = void>
inline constexpr source_token<T, detail::cte_role<T, Tag>> cte{};

template<class... Parts> requires (sizeof...(Parts) >= 2)
    && (detail::bound_sources<decltype(detail::attach_cte(std::declval<Parts>()...))>({}))
[[nodiscard]] auto with(Parts... parts)
{
    return detail::attach_cte(std::move(parts)...);
}

} // namespace refql

#endif // REFQL_CTE_H
