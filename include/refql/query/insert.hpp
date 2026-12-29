#ifndef REFQL_INSERT_H
#define REFQL_INSERT_H

#include <refql/query/combination.hpp>
#include <refql/query/returning.hpp>

namespace refql {

namespace detail {

template<table_entity T>
consteval auto supplied_columns()
{
    constexpr auto& fields = entity_descriptor<T>::columns;
    std::array<std::size_t, fields.size() - std::ranges::count(fields, true, &column_metadata::generated)> out{};
    std::size_t n = 0;
    for (std::size_t i = 0; i < fields.size(); ++i)
        if (!fields[i].generated)
            out[n++] = i;
    return out;
}

template<class T>
constexpr bool conflict_key(std::size_t i)
{
    const auto& fields = entity_descriptor<T>::columns;
    return i < fields.size() && !fields[i].generated && (fields[i].unique
        || (fields[i].primary_key && entity_descriptor<T>::key_columns.size() == 1));
}

template<table_entity T, bool Upsert>
struct insert_values : returnable<T>
{
    using entity_type = T;
    static constexpr bool ready = true;
    static constexpr auto columns = supplied_columns<T>();
    T object;
    std::size_t conflict = std::dynamic_extent;
    bool ignore = false;
    std::span<const std::size_t> group{};

    auto do_nothing(this auto self) requires Upsert
    {
        self.ignore = true;
        return self;
    }

    void visit(auto& bind) const
    {
        template for (constexpr auto i : columns)
            bind(object.[:entity_descriptor<T>::members[i]:]);
    }

    auto describe(auto&, table_metadata table, auto run) const
    {
        insert_description description{table, columns, conflict, ignore};
        description.conflict_columns = group;
        return run(description);
    }
};

template<class Q>
consteval auto select_types()
{
    using P = output_of_t<Q>;
    if constexpr (requires { typename P::values; })
        return []<class... V>(std::type_identity<std::tuple<V...>>) {
            return std::array{column_type_of<V>...};
        }(std::type_identity<typename P::values>{});
    else
        return record_types<typename Q::row_type>();
}

template<class T>
constexpr bool compatible_insert(std::span<const std::size_t> columns, std::span<const column_type> values)
{
    constexpr auto target = record_types<T>();
    if (values.empty() || columns.size() != values.size())
        return false;
    for (auto index : supplied_columns<T>())
        if (!target[index].nullable && !std::ranges::contains(columns, index))
            return false;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        auto index = columns[i];
        if (index >= target.size() || entity_descriptor<T>::columns[index].generated
            || std::ranges::contains(columns.first(i), index) || target[index].type != values[i].type
            || (values[i].nullable && !target[index].nullable))
            return false;
    }
    return true;
}

template<class T, class... Fields>
consteval auto insert_targets()
{
    if constexpr (sizeof...(Fields))
        return std::array{Fields::index...};
    else
        return supplied_columns<T>();
}

template<table_entity T, read_query Q, class Columns>
struct insert_from : returnable<T>
{
    using entity_type = T;
    static constexpr bool ready = true;
    Q query;
    Columns columns;

    void visit(auto& bind) const { visit_read(query, bind); }

    auto describe(auto& db, table_metadata table, auto run) const
    {
        return describe_read(db, query, [&](select_description source) {
            insert_description d{table, columns};
            d.source = &source;
            return run(d);
        });
    }
};

template<class Q>
concept insert_command = requires(const Q& q) {
    typename Q::entity_type;
    q.columns;
} && std::derived_from<Q, returnable<typename Q::entity_type>>;

template<class Q>
decltype(auto) insert_input(const Q& q)
{
    if constexpr (insert_command<Q>) return (q);
    else return (q.command);
}

template<class Q>
concept insert_statement = insert_command<Q> || requires(const Q& q) {
    requires insert_command<decltype(q.command)>;
    q.projection;
};

template<insert_statement Q>
auto describe_insert(auto& db, const Q& q, table_metadata table, auto run)
{
    return insert_input(q).describe(db, table, [&](insert_description d) {
        if constexpr (!insert_command<Q>) {
            d.returning = q.fields();
            d.returning_expressions = q.expressions;
            if (d.returning.empty())
                return decltype(run(d))(refql::unexpected(error{-1, -1, "empty RETURNING projection", "insert"}));
        }
        return run(d);
    });
}

template<class DB, insert_statement Q>
auto run_insert(DB& db, const Q& query, auto run)
{
    auto table = describe_table(db, std::type_identity<typename Q::entity_type>{});
    return describe_insert(db, query, table, [&](insert_description d) {
        return prepare_insert_handle(db, d).and_then([&](auto&& handle) {
            auto write = query_writer(query, "insert");
            return run(handle, write);
        });
    });
}

template<class Q, class Handle>
class prepared_insert_query
{
    Handle handle_;
    table_metadata table_;
    std::vector<std::size_t> columns_, group_;
    std::size_t conflict_;
    bool ignore_;
    std::optional<compound_shape> source_;
    std::vector<projection_term> returning_;
    std::vector<relationship_condition> expressions_;

    auto invoke(const Q& query, auto run)
    {
        shape_only db;
        return describe_insert(db, query, table_, [&](insert_description d) {
            auto write = query_writer(query, "insert");
            if (ignore_ != d.ignore || conflict_ != d.conflict || !std::ranges::equal(group_, d.conflict_columns)
                || !std::ranges::equal(columns_, d.columns) || !std::ranges::equal(returning_, d.returning)
                || !std::ranges::equal(expressions_, d.returning_expressions)
                || source_.has_value() != bool(d.source) || (d.source && !source_->matches(*d.source)))
                return decltype(run(write))(refql::unexpected(error{-1, -1, "query shape differs from prepared INSERT", "insert"}));
            return run(write);
        });
    }

public:
    prepared_insert_query(Handle handle, insert_description d)
        : handle_(std::move(handle)), table_(d.table), columns_(std::from_range, d.columns),
          group_(std::from_range, d.conflict_columns), conflict_(d.conflict), ignore_(d.ignore),
          returning_(std::from_range, d.returning), expressions_(std::from_range, d.returning_expressions)
    {
        if (d.source) source_.emplace(*d.source);
    }

    auto execute(const Q& query)
    {
        return invoke(query, [&](auto& write) {
            if constexpr (insert_command<Q>) return execute_mutation(handle_, {{}, write});
            else return collect_rows(handle_, query.projection, {}, write);
        });
    }

    template<std::same_as<memory_resource> Memory> requires (!insert_command<Q>)
    auto execute(const Q& query, Memory memory)
    {
        return invoke(query, [&](auto& write) {
            return dispatch_pmr<retrieval::pmr_eager>(handle_, query.projection, select_description{}, write, memory);
        });
    }
};

} // namespace detail

/// Owned single-row command. The existing insert(db, object) returns a key.
template<table_entity T>
[[nodiscard]] auto insert(T object)
{
    return detail::insert_values<T, false>{{}, std::move(object)};
}

template<table_entity T>
    requires (entity_descriptor<T>::key_columns.size() > 1 || detail::conflict_key<T>(entity_descriptor<T>::key_index))
[[nodiscard]] auto upsert(T object)
{
    using entity = entity_descriptor<T>;
    if constexpr (entity::key_columns.size() > 1)
        return detail::insert_values<T, true>{{}, std::move(object), std::dynamic_extent, false, entity::key_columns};
    else
        return detail::insert_values<T, true>{{}, std::move(object), entity::key_index};
}

template<table_entity T, detail::typed_field F>
    requires detail::in_scope<F, detail::single_scope<T, void>> && (detail::conflict_key<T>(F::index))
[[nodiscard]] auto upsert(T object, F)
{
    return detail::insert_values<T, true>{{}, std::move(object), F::index};
}

template<table_entity T, detail::typed_field... Fields>
    requires (sizeof...(Fields) > 1) && (detail::in_scope<Fields, detail::single_scope<T, void>> && ...)
        && (!entity_descriptor<T>::metadata.conflict_group(std::array{Fields::index...}).empty())
[[nodiscard]] auto upsert(T object, Fields...)
{
    constexpr auto group = entity_descriptor<T>::metadata.conflict_group(std::array{Fields::index...});
    return detail::insert_values<T, true>{{}, std::move(object), std::dynamic_extent, false, group};
}

template<table_entity T, std::ranges::input_range Range>
    requires (std::same_as<std::ranges::range_value_t<Range>, dynamic_field<T>>
              || std::convertible_to<std::ranges::range_reference_t<Range>, std::string_view>)
[[nodiscard]] auto dynamic_upsert(T object, Range&& keys) -> result<detail::insert_values<T, true>>
{
    std::vector<std::size_t> indices;
    for (auto&& key : keys) {
        if constexpr (std::same_as<std::ranges::range_value_t<Range>, dynamic_field<T>>) {
            indices.push_back(key.index());
        } else {
            auto field = dynamic_field<T>::resolve(key);
            if (!field)
                return refql::unexpected(std::move(field.error()));
            indices.push_back(field->index());
        }
    }
    if (indices.size() == 1 && detail::conflict_key<T>(indices.front()))
        return detail::insert_values<T, true>{{}, std::move(object), indices.front()};
    auto group = entity_descriptor<T>::metadata.conflict_group(indices);
    if (group.empty())
        return refql::unexpected(error{-1, -1, "expected a complete primary or unique key", "upsert"});
    return detail::insert_values<T, true>{{}, std::move(object), std::dynamic_extent, false, group};
}

template<table_entity T>
[[nodiscard]] auto dynamic_upsert(T object, dynamic_field<T> key) -> result<detail::insert_values<T, true>>
{
    auto index = key.column().field_index;
    if (!detail::conflict_key<T>(index))
        return refql::unexpected(error{-1, -1, "expected a supplied primary or unique key", "upsert"});
    return detail::insert_values<T, true>{{}, std::move(object), index};
}

template<table_entity T>
[[nodiscard]] auto dynamic_upsert(T object, std::string_view name)
{
    return dynamic_field<T>::resolve(name).and_then([&](auto key) { return dynamic_upsert(std::move(object), key); });
}

template<table_entity T, detail::read_query Q, detail::typed_field... Fields>
    requires (detail::in_scope<Fields, detail::single_scope<T, void>> && ...)
        && requires { detail::output_of_t<Q>::fields(); }
        && (detail::compatible_insert<T>(detail::insert_targets<T, Fields...>(), detail::select_types<Q>()))
[[nodiscard]] auto insert_select(Q query, Fields...)
{
    auto targets = detail::insert_targets<T, Fields...>();
    return detail::insert_from<T, Q, decltype(targets)>{{}, std::move(query), targets};
}

template<table_entity T, detail::read_query Q, std::ranges::input_range Range>
    requires std::same_as<std::ranges::range_value_t<Range>, dynamic_field<T>>
        && (requires { detail::output_of_t<Q>::fields(); } || detail::batch_projection<detail::output_of_t<Q>>
            || requires { typename detail::output_of_t<Q>::values; })
[[nodiscard]] auto dynamic_insert_select(Q query, Range&& fields)
    -> result<detail::insert_from<T, Q, std::vector<std::size_t>>>
{
    std::vector<std::size_t> targets;
    for (auto field : fields)
        targets.push_back(field.column().field_index);
    std::vector<detail::column_type> types;
    if constexpr (!detail::batch_projection<detail::output_of_t<Q>>) {
        constexpr auto layout = detail::select_types<Q>();
        types.assign(layout.begin(), layout.end());
    } else {
        using scope = typename Q::scope_type;
        for (auto term : detail::output_of(query).fields()) {
            template for (constexpr auto column : scope::columns) {
                using F = typename detail::scoped_field<scope, column>::type;
                if (term.column == column)
                    types.push_back(detail::column_type_of<detail::projected_type<scope, F>>);
            }
        }
    }
    if (!detail::compatible_insert<T>(targets, types))
        return refql::unexpected(error{-1, -1, "incompatible insert projection", "insert_select"});
    return detail::insert_from<T, Q, std::vector<std::size_t>>{{}, std::move(query), std::move(targets)};
}

template<class DB, detail::insert_statement Q>
[[nodiscard]] auto prepare_insert(DB& db, const Q& query)
{
    auto table = describe_table(db, std::type_identity<typename Q::entity_type>{});
    return detail::describe_insert(db, query, table, [&](insert_description d) {
        return prepare_insert_handle(db, d).transform([&](auto&& handle) {
            return detail::prepared_insert_query<Q, std::remove_cvref_t<decltype(handle)>>(std::move(handle), d);
        });
    });
}

template<class DB, detail::insert_command Q>
[[nodiscard]] result<std::int64_t> execute(DB& db, const Q& query)
{
    return detail::run_insert(db, query, [](auto& handle, auto& write) {
        return execute_mutation(handle, {{}, write});
    });
}

template<class DB, detail::insert_command Q, class P>
[[nodiscard]] auto execute(DB& db, const detail::returning_write<Q, P>& query)
{
    return detail::run_insert(db, query, [&](auto& handle, auto& write) {
        return detail::collect_rows(handle, query.projection, {}, write);
    });
}

} // namespace refql

#endif // REFQL_INSERT_H
