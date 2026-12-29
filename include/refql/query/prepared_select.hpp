#ifndef REFQL_PREPARED_SELECT_H
#define REFQL_PREPARED_SELECT_H

#include <refql/query/execution.hpp>

namespace refql {

namespace detail {

template<class DB>
concept preparable_backend = requires(DB& db, select_description description) {
    prepare_select_handle(db, description);
};

// Source roles are fixed by type. Runtime builders can change join edges,
// distinctness, ordering and HAVING even when grouping keys are static.
struct runtime_clauses
{
    std::vector<join_term> joins;
    std::vector<expression_node> predicate;
    std::vector<relationship_condition> relationships;
    std::vector<relationship_condition> ordered_counts;
    std::vector<sort_term> ordering;
    std::vector<column_ref> grouping;
    std::vector<expression_node> having;
    std::vector<relationship_condition> keys, tests;
    bool limit;
    bool offset;
    bool distinct;

    explicit runtime_clauses(select_description d)
        : joins(std::from_range, d.joins), predicate(std::from_range, d.predicate),
          relationships(std::from_range, d.relationships), ordered_counts(std::from_range, d.ordered_counts),
          ordering(std::from_range, d.ordering),
          grouping(std::from_range, d.grouping), having(std::from_range, d.having),
          keys(std::from_range, d.key_expressions), tests(std::from_range, d.having_expressions),
          limit(d.has_limit), offset(d.has_offset), distinct(d.distinct) {}

    bool matches(select_description d) const
    {
        return std::ranges::equal(joins, d.joins) && distinct == d.distinct && limit == d.has_limit && offset == d.has_offset
            && std::ranges::equal(relationships, d.relationships) && std::ranges::equal(ordered_counts, d.ordered_counts)
            && std::ranges::equal(predicate, d.predicate) && std::ranges::equal(ordering, d.ordering)
            && std::ranges::equal(keys, d.key_expressions) && std::ranges::equal(tests, d.having_expressions)
            && std::ranges::equal(grouping, d.grouping) && std::ranges::equal(having, d.having);
    }
};

struct window_shape
{
    std::vector<column_ref> partition;
    std::vector<sort_term> ordering;
    frame_edge first;
    frame_edge last;
    std::vector<relationship_condition> expressions;

    explicit window_shape(window_description w)
        : partition(std::from_range, w.partition), ordering(std::from_range, w.ordering),
          first(w.first), last(w.last), expressions(std::from_range, w.expressions) {}

    bool matches(window_description w) const
    {
        return first == w.first && last == w.last && std::ranges::equal(partition, w.partition)
            && std::ranges::equal(ordering, w.ordering) && std::ranges::equal(expressions, w.expressions);
    }
};

struct runtime_selection
{
    std::vector<projection_term> fields;
    std::vector<window_shape> windows;
    std::vector<relationship_condition> counts;
    std::vector<value_storage> expressions;

    explicit runtime_selection(select_description d)
        : fields(std::from_range, d.projection), counts(std::from_range, d.projected_counts)
    {
        expressions.reserve(d.expressions.size());
        for (auto program : d.expressions)
            expressions.push_back({{std::from_range, program.nodes}, {std::from_range, program.conditions}});
        windows.reserve(d.windows.size());
        for (auto spec : d.windows)
            windows.emplace_back(spec);
    }

    bool matches(select_description d) const
    {
        return std::ranges::equal(expressions, d.expressions, &value_storage::matches)
            && std::ranges::equal(counts, d.projected_counts) && std::ranges::equal(fields, d.projection)
            && std::ranges::equal(windows, d.windows,
                [](const window_shape& shape, window_description w) { return shape.matches(w); });
    }
};

struct static_clauses
{
    explicit static_clauses(select_description) {}
    static constexpr bool matches(select_description) { return true; }
};

template<class Projection>
inline constexpr bool batch_projection = false;

template<class T, class Scope>
inline constexpr bool batch_projection<dynamic_projection<T, Scope>> = true;

// Source identities and tree topology are fixed by the query type.
// Snapshot the runtime choices in every branch, never the bound values.
struct compound_shape
{
    std::vector<std::pair<runtime_clauses, runtime_selection>> leaves;
    struct link_shape
    {
        column_ref outer, inner;
        std::vector<relationship_condition> operands;
    };
    std::vector<link_shape> links;

    explicit compound_shape(select_description d)
    {
        auto save = [&](this auto& self, select_description branch) -> void {
            if (auto node = branch.combination) {
                links.push_back({node->outer, node->inner, {std::from_range, node->operands}});
                self(node->left);
                self(node->right);
            } else {
                leaves.emplace_back(branch, branch);
            }
        };
        save(d);
    }

    bool matches(select_description d) const
    {
        auto leaf = leaves.begin();
        auto link = links.begin();
        auto check = [&](this auto& self, select_description branch) -> bool {
            if (auto node = branch.combination) {
                if (link == links.end() || link->outer != node->outer || link->inner != node->inner
                    || !std::ranges::equal(link->operands, node->operands))
                    return false;
                ++link;
                return self(node->left) && self(node->right);
            }
            if (leaf == leaves.end())
                return false;
            auto& [clauses, selection] = *leaf++;
            return clauses.matches(branch) && selection.matches(branch);
        };
        return check(d) && leaf == leaves.end() && link == links.end();
    }
};

template<class Query, class Base, class Projection, class Handle>
class prepared_select
{
    static constexpr bool compound = requires { Query::combination; };
    using clauses = std::conditional_t<compound, compound_shape,
        std::conditional_t<requires { Base::description.has_limit; }, static_clauses, runtime_clauses>>;
    static constexpr bool fixed_output = [] {
        if constexpr (requires { requires Projection::runtime_values != 0; })
            return false;
        if constexpr (requires { Projection::fields(); })
            return std::ranges::none_of(Projection::fields(), [](auto term) { return term.related_count || term.window != window_kind::none; });
        return false;
    }();
    using selection = std::conditional_t<compound || fixed_output, static_clauses, runtime_selection>;
    using sources = std::array<source_description, compound ? 0 : Base::scope_type::size>;

    Handle handle_;
    sources sources_;
    [[no_unique_address]] clauses clauses_;
    [[no_unique_address]] selection selection_;

    template<retrieval Mode>
    auto run(const Base& base, auto&& projection, auto&... args)
    {
        auto checked = [&](select_description d) {
            auto dispatch = [&] {
                return dispatch_select<Mode>(handle_, base, std::forward<decltype(projection)>(projection), d, args...);
            };
            if (!clauses_.matches(d) || !selection_.matches(d))
                return decltype(dispatch())(refql::unexpected(error{-1, -1,
                    "query shape differs from prepared SELECT", "select"}));
            return dispatch();
        };
        if constexpr (compound) {
            shape_only metadata;
            return describe_read(metadata, base, checked);
        } else {
            return with_description(base, projection, sources_, checked);
        }
    }

    template<retrieval Mode>
    auto invoke(auto&& query, auto&... args)
    {
        if constexpr (compound)
            return run<Mode>(query, output_of(query), args...);
        else if constexpr (std::same_as<Query, Base>)
            return run<Mode>(query, Projection{}, args...);
        else
            return run<Mode>(query.base, std::forward<decltype(query)>(query).projection, args...);
    }

public:
    using query_type = Query;
    using row_type = typename Projection::row_type;

    prepared_select(Handle&& handle, const sources& tables, select_description d)
        : handle_(std::move(handle)), sources_(tables), clauses_(d), selection_(d) {}

    REFQL_COPY_PROTECTOR(prepared_select);
    prepared_select(prepared_select&&) = default;
    prepared_select& operator=(prepared_select&&) = delete;

    [[nodiscard]] auto execute(const Query& query) { return invoke<retrieval::eager>(query); }

    template<std::same_as<memory_resource> Memory>
    [[nodiscard]] auto execute(const Query& query, Memory memory)
    {
        return invoke<retrieval::pmr_eager>(query, memory);
    }

    template<std::same_as<memory_resource> Memory> requires batch_projection<Projection>
    [[nodiscard]] auto execute_batch(const Query& query, Memory memory)
    {
        return invoke<retrieval::pmr_batch>(query, memory);
    }

    template<std::same_as<memory_resource> Memory, class... Options> requires cursor_backend<Handle, Options...>
    [[nodiscard]] auto stream(const Query& query, Memory memory, const Options&... options)
    {
        return invoke<retrieval::pmr_lazy>(query, memory, options...);
    }

    [[nodiscard]] auto execute_batch(const Query& query)
        requires batch_projection<Projection>
    {
        return invoke<retrieval::batch>(query);
    }

    template<class Visitor, class... Options>
        requires cursor_backend<Handle, Options...> && view_visitor<Visitor, Projection>
    [[nodiscard]] result<void> for_each_view(const Query& query, Visitor&& visit, const Options&... options)
    {
        return invoke<retrieval::borrowed>(query, visit, options...);
    }

    template<class... Options> requires cursor_backend<Handle, Options...>
    [[nodiscard]] auto stream(const Query& query, const Options&... options)
    {
        return invoke<retrieval::lazy>(query, options...);
    }

    template<class... Options> requires cursor_backend<Handle, Options...>
    [[nodiscard]] auto stream(Query&& query, const Options&... options)
    {
        return invoke<retrieval::lazy>(std::move(query), options...);
    }
};

template<class Query, class DB, class Base, class Projection>
auto prepare_query(DB& db, const Base& base, const Projection& projection)
{
    const auto sources = Base::scope_type::describe_sources(db);
    return with_description(base, projection, sources, [&](select_description description) {
        return prepare_select_handle(db, description).transform([&](auto&& handle) {
            using operation = prepared_select<Query, Base, Projection, std::remove_cvref_t<decltype(handle)>>;
            return operation(std::move(handle), sources, description);
        });
    });
}

} // namespace detail

/// Prepare immediately. Each execution takes a query of the same type and shape with fresh operands.
template<detail::preparable_backend DB, detail::entity_query Query>
[[nodiscard]] auto prepare_select(DB& db, const Query& query)
{
    return detail::prepare_query<Query>(db, query, detail::record_projection<typename Query::entity_type>{});
}

template<detail::preparable_backend DB, class Query, class Projection>
[[nodiscard]] auto prepare_select(DB& db, const projected_query<Query, Projection>& query)
{
    return detail::prepare_query<projected_query<Query, Projection>>(db, query.base, query.projection);
}

} // namespace refql

#endif // REFQL_PREPARED_SELECT_H
