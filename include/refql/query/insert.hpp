#ifndef REFQL_INSERT_H
#define REFQL_INSERT_H

#include <refql/query/combination.hpp>
#include <refql/query/partial_insert.hpp>

namespace refql {

namespace detail {

template<table_entity T>
consteval auto supplied_columns()
{
    constexpr auto& fields = entity_descriptor<T>::columns;
    std::array<std::size_t, entity_descriptor<T>::metadata.insert_width()> out{};
    std::size_t n = 0;
    for (std::size_t i = 0; i < fields.size(); ++i)
        if (fields[i].insertable())
            out[n++] = i;
    return out;
}

template<class T>
constexpr bool conflict_key(std::size_t i)
{
    const auto& fields = entity_descriptor<T>::columns;
    return i < fields.size() && fields[i].insertable() && (fields[i].unique
        || (fields[i].primary_key && entity_descriptor<T>::key_columns.size() == 1));
}

// Only conflict actions can resolve the proposed row. Unqualified fields
// always denote the stored row, unlike a self join with ambiguous columns.
struct excluded_role {};

template<class T>
struct conflict_scope : query_scope<source_info<T>, source_info<T, excluded_role>>
{
    using stored_scope = single_scope<T, void>;

    template<class U, class Role>
    static consteval bool accepts()
    {
        return std::same_as<T, U> && (std::same_as<Role, excluded_role>
            || stored_scope::template accepts<U, Role>());
    }

    template<class U, class Role> requires (accepts<U, Role>())
    static consteval std::size_t source_index() { return std::same_as<Role, excluded_role> ? 1 : 0; }

    template<std::meta::info Member, class Role> requires (accepts<member_owner<Member>, Role>())
    static consteval column_ref resolve()
    {
        return {source_index<T, Role>(), column_index<T, Member>()};
    }
};

enum class conflict_mode { standard, custom, dynamic };

template<table_entity T, bool Upsert, conflict_mode Mode = conflict_mode::standard>
struct insert_values : returnable<T>
{
    using entity_type = T;
    static constexpr bool ready = true;
    static constexpr auto columns = supplied_columns<T>();
    T object;
    std::size_t conflict = std::dynamic_extent;
    bool ignore = false;
    std::span<const std::size_t> group{};

    std::array<bool, entity_descriptor<T>::columns.size()> omitted{};
    bool invalid_omission = false;

    using scope = conflict_scope<T>;
    using field_type = dynamic_field<T, scope>;
    using predicate_type = dynamic_predicate<T, void, scope>;
    static constexpr bool dynamic_mode = Mode == conflict_mode::dynamic;
    static constexpr bool custom = Mode != conflict_mode::standard;
    using changes = dynamic_mutation<T, crud_operation::update, scope>;
    [[no_unique_address]] std::conditional_t<custom, changes, no_operand> action{};

    [[nodiscard]] static auto resolve(std::string_view name) requires Upsert
    { return field_type::resolve(0, name); }

    [[nodiscard]] static auto resolve_excluded(std::string_view name) requires Upsert
    { return field_type::resolve(1, name); }

    template<class V>
    [[nodiscard]] static auto resolve_excluded_as(std::string_view name) requires Upsert
    {
        return resolve_excluded(name).and_then([](auto field) { return field.template as<V>(); });
    }

private:
    template<conflict_mode Next>
    auto with_action() &&
    {
        insert_values<T, true, Next> next{{}, std::move(object), conflict, ignore, group};
        next.omitted = omitted;
        next.invalid_omission = invalid_omission;
        if constexpr (custom) next.action = std::move(action);
        return next;
    }

    bool key(std::size_t index) const
    { return index == conflict || std::ranges::contains(group, index); }

    static decltype(auto) finish(auto&& self)
    {
        if constexpr (std::is_lvalue_reference_v<decltype(self)>) return (self);
        else return insert_values(std::move(self));
    }

public:
    template<typed_field... F>
        requires (sizeof...(F) > 0) && (in_scope<F, single_scope<T, void>> && ...)
            && ((entity_descriptor<T>::columns[F::index].insertable()
                 && !entity_descriptor<T>::columns[F::index].required()) && ...)
    [[nodiscard]] auto omit(this auto self, F...)
    {
        auto skip = [&](std::size_t i) {
            if (self.key(i) || self.omitted[i]) self.invalid_omission = true;
            self.omitted[i] = true;
        };
        (skip(F::index), ...);
        return self;
    }

    [[nodiscard]] result<void> omit(dynamic_field<T> field) &
    {
        const auto i = field.index();
        const auto& column = entity_descriptor<T>::columns[i];
        if (invalid_omission || !column.insertable() || column.required() || key(i) || omitted[i]) {
            invalid_omission = true;
            return unexpected(error{-1, -1, "invalid insert omission", "insert"});
        }
        omitted[i] = true;
        return {};
    }

    [[nodiscard]] result<void> omit(std::string_view name) &
    {
        auto field = dynamic_field<T>::resolve(name);
        if (!field) {
            invalid_omission = true;
            return unexpected(std::move(field.error()));
        }
        return omit(*field);
    }

    [[nodiscard]] auto dynamic(this auto self) requires (Upsert && !dynamic_mode)
    { return std::move(self).template with_action<conflict_mode::dynamic>(); }

    template<class F, class V> requires (Upsert && !dynamic_mode) && assignable_field<T, F, V, scope>
    [[nodiscard]] auto set(this auto self, F field, V&& value)
    {
        const bool forbidden = self.key(F::index);
        auto next = std::move(self).template with_action<conflict_mode::custom>();
        if (forbidden) (void)next.action.reject_conflict({-1, -1, "cannot assign a conflict key", "upsert"});
        else next.action.set(field, std::forward<V>(value));
        return next;
    }

    template<class F, class V> requires dynamic_mode && assignable_field<T, F, V, scope>
    decltype(auto) set(this auto&& self, F field, V&& value)
    {
        if (self.key(F::index)) (void)self.action.reject_conflict({-1, -1, "cannot assign a conflict key", "upsert"});
        else self.action.set(field, std::forward<V>(value));
        return finish(std::forward<decltype(self)>(self));
    }

    template<class V>
    [[nodiscard]] result<void> set(dynamic_field<T> field, V&& value) & requires dynamic_mode
    {
        if (key(field.index()))
            return action.reject_conflict({-1, -1, "cannot assign a conflict key", "upsert"});
        if constexpr (std::same_as<std::remove_cvref_t<V>, field_type>) {
            return value.template visit<void>([&](auto source) { return action.set(field, source); });
        } else
            return action.set(field, std::forward<V>(value));
    }

    template<class V>
    [[nodiscard]] result<void> set(std::string_view name, V&& value) & requires dynamic_mode
    {
        auto field = dynamic_field<T>::resolve(name);
        if (!field) return action.reject_conflict(std::move(field.error()));
        return set(*field, std::forward<V>(value));
    }

    template<class V>
    [[nodiscard]] result<void> set(field_type field, V&& value) & requires dynamic_mode
    {
        if (field.column().source_index)
            return action.reject_conflict({-1, -1, "cannot assign an incoming column", "upsert"});
        return set(field.name(), std::forward<V>(value));
    }

    [[nodiscard]] auto where(this auto self, predicate_type predicate) requires (Upsert && !dynamic_mode)
    {
        auto next = std::move(self).template with_action<conflict_mode::custom>();
        next.action.where(std::move(predicate));
        return next;
    }

    decltype(auto) where(this auto&& self, predicate_type predicate) requires dynamic_mode
    {
        self.action.where(std::move(predicate));
        return finish(std::forward<decltype(self)>(self));
    }

    auto do_nothing(this auto self) requires Upsert
    {
        self.ignore = true;
        return self;
    }

    void visit(auto& bind) const
    {
        template for (constexpr auto i : columns)
            if (!omitted[i]) bind(object.[:entity_descriptor<T>::members[i]:]);
        if constexpr (custom) action.visit(bind);
    }

    auto describe(auto&, table_metadata table, auto run) const
    {
        std::array<std::size_t, columns.size()> selected{};
        std::size_t count = 0;
        for (auto i : columns)
            if (!omitted[i]) selected[count++] = i;
        insert_description description{table, std::span(selected).first(count), conflict, ignore};
        if (invalid_omission)
            return decltype(run(description))(unexpected(error{-1, -1, "invalid insert omission", "insert"}));
        description.conflict_columns = group;
        if constexpr (custom) {
            auto update = action.describe(table);
            if (!update) return decltype(run(description))(refql::unexpected(std::move(update.error())));
            if (!update->assignments.empty() || !update->predicate.empty()) {
                if (ignore)
                    return decltype(run(description))(refql::unexpected(error{-1, -1,
                        "do_nothing cannot have assignments or a predicate", "upsert"}));
                description.on_conflict = &*update;
                return run(description);
            }
        }
        return run(description);
    }
};

template<table_entity T>
using dynamic_upsert_values = insert_values<T, true, conflict_mode::dynamic>;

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
    if (!complete_insert<T>(columns)) return false;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        auto index = columns[i];
        if (index >= target.size() || !entity_descriptor<T>::columns[index].insertable()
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
    requires Q::ready;
    requires requires { q.columns; } || std::same_as<Q, dynamic_partial_insert<typename Q::entity_type>>;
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
            auto programs = q.expressions();
            d.returning_expressions = programs;
            if (d.returning.empty())
                return decltype(run(d))(refql::unexpected(error{-1, -1, "empty RETURNING projection", "insert"}));
            return run(d);
        } else {
            return run(d);
        }
    });
}

template<class DB, insert_statement Q>
auto run_insert(DB& db, const Q& query, auto run)
{
    auto table = describe_table(db, std::type_identity<typename Q::entity_type>{});
    return describe_insert(db, query, table, [&](insert_description d) {
        return prepare_insert_handle(db, d).and_then([&](auto&& handle) {
            auto write = query_writer(query, "insert");
            auto&& once = write_handle<true>(handle);
            return run(once, write);
        });
    });
}

// Existing prepared upserts can switch between typed and runtime target
// selection. Preserve the entity and projection types and check action
// structure at execution, independently of the builder mode.
template<class Q>
struct insert_signature : std::type_identity<Q> {};

template<class T, conflict_mode Mode>
struct insert_signature<insert_values<T, true, Mode>> : std::type_identity<insert_values<T, true>> {};

template<class Q, class P>
struct insert_signature<returning_write<Q, P>>
    : std::type_identity<returning_write<typename insert_signature<Q>::type, P>> {};

template<class Q, class Other>
concept same_insert = std::same_as<typename insert_signature<Q>::type, typename insert_signature<Other>::type>;

template<class Q, class Handle>
class prepared_insert_query
{
    Handle handle_;
    table_metadata table_;
    std::vector<std::size_t> columns_, group_;
    std::size_t conflict_;
    bool ignore_;
    std::optional<compound_shape> source_;
    std::optional<mutation_shape> action_;
    std::vector<projection_term> returning_;
    std::vector<value_storage> expressions_;

    auto invoke(const auto& query, auto run)
    {
        shape_only db;
        return describe_insert(db, query, table_, [&](insert_description d) {
            auto write = query_writer(query, "insert");
            if (ignore_ != d.ignore || conflict_ != d.conflict || !std::ranges::equal(group_, d.conflict_columns)
                || !std::ranges::equal(columns_, d.columns) || !std::ranges::equal(returning_, d.returning)
                || !std::ranges::equal(expressions_, d.returning_expressions, &value_storage::matches)
                || action_.has_value() != bool(d.on_conflict) || (d.on_conflict && !action_->matches(*d.on_conflict))
                || source_.has_value() != bool(d.source) || (d.source && !source_->matches(*d.source)))
                return decltype(run(write))(refql::unexpected(error{-1, -1, "query shape differs from prepared INSERT", "insert"}));
            return run(write);
        });
    }

public:
    prepared_insert_query(Handle handle, insert_description d)
        : handle_(std::move(handle)), table_(d.table), columns_(std::from_range, d.columns),
          group_(std::from_range, d.conflict_columns), conflict_(d.conflict), ignore_(d.ignore),
          returning_(std::from_range, d.returning), expressions_(snapshot_values(d.returning_expressions))
    {
        if (d.source) source_.emplace(*d.source);
        if (d.on_conflict) action_.emplace(*d.on_conflict);
    }

    auto execute(const same_insert<Q> auto& query)
    {
        return invoke(query, [&](auto& write) {
            if constexpr (insert_command<Q>) return execute_mutation(handle_, {{}, write});
            else return collect_rows(handle_, query.projection, {}, write);
        });
    }

    template<std::same_as<pmr::memory_resource> Memory> requires (!insert_command<Q>)
    auto execute(const same_insert<Q> auto& query, Memory memory)
    {
        return invoke(query, [&](auto& write) {
            return dispatch_pmr<retrieval::pmr_eager>(handle_, query.projection, select_description{}, write, memory);
        });
    }
};

} // namespace detail

/// Owned single-row command. The existing insert(db, object) returns a key.
template<table_entity T>
[[nodiscard]] auto insert()
{
    return detail::partial_insert<T>{};
}

template<table_entity T>
[[nodiscard]] auto dynamic_insert()
{
    return detail::dynamic_partial_insert<T>{};
}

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

/// Reference the proposed row in a conflict SET or WHERE.
template<detail::typed_field F>
    requires detail::in_scope<F, detail::single_scope<typename F::owner_type, void>>
[[nodiscard]] constexpr auto excluded(F)
{
    return field_expression<F::member, detail::excluded_role>{};
}

template<table_entity T> requires requires(T value) { upsert(std::move(value)); }
[[nodiscard]] auto dynamic_upsert(T object)
{
    return upsert(std::move(object)).dynamic();
}

template<table_entity T, std::ranges::input_range Range>
    requires (std::same_as<std::ranges::range_value_t<Range>, dynamic_field<T>>
              || std::convertible_to<std::ranges::range_reference_t<Range>, std::string_view>)
[[nodiscard]] auto dynamic_upsert(T object, Range&& keys) -> result<detail::dynamic_upsert_values<T>>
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
        return detail::dynamic_upsert_values<T>{{}, std::move(object), indices.front()};
    auto group = entity_descriptor<T>::metadata.conflict_group(indices);
    if (group.empty())
        return refql::unexpected(error{-1, -1, "expected a complete primary or unique key", "upsert"});
    return detail::dynamic_upsert_values<T>{{}, std::move(object), std::dynamic_extent, false, group};
}

template<table_entity T>
[[nodiscard]] auto dynamic_upsert(T object, dynamic_field<T> key) -> result<detail::dynamic_upsert_values<T>>
{
    auto index = key.column().field_index;
    if (!detail::conflict_key<T>(index))
        return refql::unexpected(error{-1, -1, "expected a supplied primary or unique key", "upsert"});
    return detail::dynamic_upsert_values<T>{{}, std::move(object), index};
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
