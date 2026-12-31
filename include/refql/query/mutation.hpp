#ifndef REFQL_MUTATION_H
#define REFQL_MUTATION_H

#include <algorithm>
#include <array>
#include <tuple>
#include <variant>
#include <vector>

#include <refql/query/returning.hpp>

namespace refql {

namespace detail {

template<class T, class F, class V, class Scope = single_scope<T, void>>
concept computed_assignment = row_value<std::remove_cvref_t<V>>
    && std::same_as<typename F::value_type, typename std::remove_cvref_t<V>::value_type>
    && (std::remove_cvref_t<V>::template accepts<Scope>())
    && (is_optional<typename F::member_type>
        || !std::remove_cvref_t<V>::template nullable<Scope>());

template<class T, class F, class V, class Scope = single_scope<T, void>>
concept assignable_field = std::same_as<typename F::owner_type, T>
    && std::same_as<F, field_expression<F::member, typename F::role_type>>
    && (single_scope<T, void>::template accepts<T, typename F::role_type>())
    && (!entity_descriptor<T>::columns[F::index].primary_key)
    && (!entity_descriptor<T>::columns[F::index].generated)
    && (computed_assignment<T, F, V, Scope>
        || (requires { typename Scope::stored_scope; } && typed_field<std::remove_cvref_t<V>>
            && in_scope<std::remove_cvref_t<V>, Scope>
            && std::same_as<typename F::value_type, typename std::remove_cvref_t<V>::value_type>
            && (is_optional<typename F::member_type> || !is_optional<typename std::remove_cvref_t<V>::member_type>))
        || compatible_operand<typename F::value_type, V>
        || (is_optional<typename F::member_type>
            && (std::same_as<std::remove_cvref_t<V>, std::nullopt_t>
                || compatible_operand<typename F::member_type, V>)));

template<class F, class V>
auto assignment_value(V&& value)
{
    if constexpr (computed<std::remove_cvref_t<V>> || typed_field<std::remove_cvref_t<V>>)
        return std::forward<V>(value);
    else if constexpr (std::same_as<std::remove_cvref_t<V>, std::nullopt_t>
                  || std::same_as<typename F::member_type, std::remove_cvref_t<V>>)
        return typename F::member_type(std::forward<V>(value));
    else
        return typename F::member_type(own_operand<typename F::value_type>(std::forward<V>(value)));
}

template<class T, class V, class Scope = single_scope<T, void>>
consteval assignment_input assignment_shape()
{
    if constexpr (computed<V>)
        return {.operation = assignment_kind::expression, .domain = scalar_domain<typename V::value_type>()};
    else if constexpr (typed_field<V>)
        return {.operation = assignment_kind::column, .column = projected_column<Scope, V>()};
    return {};
}

template<std::size_t Index, class V>
struct assignment_entry
{
    static constexpr auto index = Index;
    using type = V;
};

// SET retains optional members so that NULL uses the member's own codec.
template<class T, std::size_t... I>
auto assignment_types(std::index_sequence<I...>) -> std::variant<member_at<T, I>...>;

template<class T>
struct mutation_base : returnable<T>, relationship_filters<T>
{
    using entity_type = T;

    [[nodiscard]] static auto resolve(std::string_view name) { return dynamic_field<T>::resolve(name); }
};

template<class Q>
concept executable_mutation = std::derived_from<Q, mutation_base<typename Q::entity_type>> && Q::ready;

template<crud_operation Kind>
error mutation_error(std::string message)
{
    return {-1, -1, std::move(message), Kind == crud_operation::update ? "update" : "erase"};
}

template<class T, crud_operation Kind, class Scope = single_scope<T, void>>
class dynamic_mutation : public mutation_base<T>
{
    using value_type = decltype(assignment_types<T>(
        std::make_index_sequence<entity_descriptor<T>::members.size()>{}));
    using filter_type = dynamic_select_query<T, void, join_plan<Scope>>;
    static constexpr bool conflict = requires { typename Scope::stored_scope; };
    filter_type filter_;
    std::vector<std::size_t> columns_;
    std::vector<value_type> values_;
    std::vector<assignment_input> inputs_;
    relationship_bindings expressions_;
    bool all_ = false;
    std::optional<error> error_;

    static decltype(auto) finish(auto&& self)
    {
        if constexpr (std::is_lvalue_reference_v<decltype(self)>)
            return (self);
        else
            return dynamic_mutation(std::move(self));
    }

    // A failed runtime assignment must never turn into a partial update.
    result<void> reject(error cause)
    {
        if (!error_)
            error_ = std::move(cause);
        return refql::unexpected(*error_);
    }

    template<std::size_t I, class V>
    void append(V value)
    {
        if (std::ranges::contains(columns_, I)) {
            error_ = mutation_error<Kind>("duplicate assignment");
            return;
        }
        columns_.push_back(I);
        inputs_.push_back(assignment_shape<T, V, Scope>());
        if constexpr (computed<V>) {
            inputs_.back().expression_index = sql::ast::index_of(expressions_.shapes.size());
            auto bound = bind_scalar<Scope>(value);
            if (bound.shape.issue != relationship_issue::none)
                error_ = mutation_error<Kind>("unsupported dynamic assignment operand");
            expressions_.append(std::move(bound));
        } else if constexpr (!typed_field<V>) {
            values_.emplace_back(std::in_place_index<I>, std::move(value));
        }
    }

public:
    static constexpr auto kind = Kind;
    static constexpr bool ready = true; // Validated at execution or preparation.

    dynamic_mutation() = default;

    template<std::size_t... I, class... V>
    explicit dynamic_mutation(dynamic_select_query<T> filter, bool all, std::index_sequence<I...>,
                              std::tuple<V...>&& values)
        : filter_(std::move(filter)), all_(all)
    {
        columns_.reserve(sizeof...(I));
        values_.reserve(sizeof...(I));
        inputs_.reserve(sizeof...(I));
        std::apply([&](auto&&... value) { (append<I>(std::move(value)), ...); }, std::move(values));
    }

    decltype(auto) where(this auto&& self, typename filter_type::predicate_type predicate)
    {
        self.filter_.where(std::move(predicate));
        return finish(std::forward<decltype(self)>(self));
    }

    decltype(auto) all_rows(this auto&& self)
    {
        self.all_ = true;
        return finish(std::forward<decltype(self)>(self));
    }

    template<class F, class V> requires (Kind == crud_operation::update) && assignable_field<T, F, V, Scope>
    decltype(auto) set(this auto&& self, F, V&& value)
    {
        self.template append<F::index>(assignment_value<F>(std::forward<V>(value)));
        return finish(std::forward<decltype(self)>(self));
    }

    template<class V> requires (Kind == crud_operation::update)
    [[nodiscard]] result<void> set(dynamic_field<T> field, V&& value) &
    {
        if (error_)
            return refql::unexpected(*error_);
        template for (constexpr auto member : entity_descriptor<T>::members) {
            using F = field_expression<member>;
            if (field.index() == F::index) {
                if constexpr (assignable_field<T, F, V, Scope>) {
                    append<F::index>(assignment_value<F>(std::forward<V>(value)));
                    if (error_)
                        return refql::unexpected(*error_);
                    return {};
                }
            }
        }
        return reject(mutation_error<Kind>("invalid assignment for " + std::string(field.name())));
    }

    template<class V> requires (Kind == crud_operation::update)
    [[nodiscard]] result<void> set(std::string_view name, V&& value) &
    {
        auto field = this->resolve(name);
        if (!field)
            return reject(std::move(field.error()));
        return set(*field, std::forward<V>(value));
    }

    result<void> reject_conflict(error cause) requires conflict
    {
        cause.operation = "upsert";
        return reject(std::move(cause));
    }

    result<mutation_description> describe(table_metadata table) const &
    {
        if (error_)
            return refql::unexpected(*error_);
        if (columns_.size() != inputs_.size() || (!conflict && Kind == crud_operation::update && columns_.empty()))
            return refql::unexpected(mutation_error<Kind>("missing or incomplete assignments"));
        auto predicate = filter_.description().predicate;
        if (!conflict && predicate.empty() != all_)
            return refql::unexpected(mutation_error<Kind>("specify either a predicate or all_rows"));
        return mutation_description{table, Kind, columns_, predicate, conflict ? predicate.empty() : all_, inputs_, {},
                                    filter_.description().relationships, expressions_.shapes};
    }

    void visit(auto& bind) const
    {
        if (expressions_.shapes.empty()) {
            for (const auto& value : values_) std::visit(bind, value);
        } else {
            auto field = values_.begin();
            auto operand = expressions_.values.begin();
            for (auto calc : inputs_) {
                if (calc.operation == assignment_kind::expression) {
                    auto n = expressions_.shapes[calc.expression_index].parameters();
                    while (n--) bind(*operand++);
                } else if (calc.operation == assignment_kind::parameter)
                    std::visit(bind, *field++);
            }
        }
        filter_.visit(bind);
    }
};

template<class T, crud_operation Kind, class Filter = select_query<T>, bool All = false, class... Entries>
class mutation : public mutation_base<T>
{
    Filter filter_;
    std::tuple<typename Entries::type...> values_;
    static constexpr std::array<std::size_t, sizeof...(Entries)> columns_{Entries::index...};
    static constexpr auto inputs_ = [] {
        std::array<assignment_input, sizeof...(Entries)> inputs{assignment_shape<T, typename Entries::type>()...};
        std::size_t next = 0;
        for (auto& input : inputs)
            if (input.operation == assignment_kind::expression)
                input.expression_index = sql::ast::index_of(next++);
        return inputs;
    }();
    static constexpr bool filtered = !Filter::description.predicate.empty();
    static constexpr auto programs = std::ranges::count(inputs_, assignment_kind::expression,
                                                        &assignment_input::operation);
    [[no_unique_address]] std::array<relationship_condition, programs> expressions_;

public:
    static constexpr auto kind = Kind;
    static constexpr bool ready = (All || filtered) && (Kind == crud_operation::erase || sizeof...(Entries) != 0);

    mutation(Filter filter, std::tuple<typename Entries::type...> values)
        : filter_(std::move(filter)), values_(std::move(values))
    {
        if constexpr (programs) {
            std::size_t next = 0;
            auto add = [&]<class V>(const V& value) {
                if constexpr (assignment_shape<T, V>().operation == assignment_kind::expression)
                    expressions_[next++] = scalar_shape<single_scope<T, void>>(value);
            };
            std::apply([&](const auto&... items) { (add(items), ...); }, values_);
        }
    }

    [[nodiscard]] auto dynamic(this auto self)
    {
        return dynamic_mutation<T, Kind>(std::move(self.filter_).dynamic(), All,
                                         std::index_sequence<Entries::index...>{}, std::move(self.values_));
    }

    template<class F, class V>
        requires (Kind == crud_operation::update) && assignable_field<T, F, V> && ((Entries::index != F::index) && ...)
    [[nodiscard]] auto set(this auto self, F, V&& value)
    {
        auto added = std::tuple{assignment_value<F>(std::forward<V>(value))};
        using entry = assignment_entry<F::index, std::tuple_element_t<0, decltype(added)>>;
        return mutation<T, Kind, Filter, All, Entries..., entry>(
            std::move(self.filter_), std::tuple_cat(std::move(self.values_), std::move(added)));
    }

    template<class P> requires (!All) && predicate_for<P, single_scope<T, void>>
    [[nodiscard]] auto where(this auto self, P predicate)
    {
        auto filter = std::move(self.filter_).where(std::move(predicate));
        return mutation<T, Kind, decltype(filter), false, Entries...>(std::move(filter), std::move(self.values_));
    }

    [[nodiscard]] auto where(this auto self, typename dynamic_select_query<T>::predicate_type predicate)
        requires (!All)
    {
        return std::move(self).dynamic().where(std::move(predicate));
    }

    [[nodiscard]] auto all_rows(this auto self) requires (!filtered && !All)
    {
        return mutation<T, Kind, Filter, true, Entries...>(std::move(self.filter_), std::move(self.values_));
    }

    result<mutation_description> describe(table_metadata table) const
    {
        return mutation_description{table, Kind, columns_, Filter::description.predicate, All, inputs_, {}, {}, expressions_};
    }

    void visit(auto& bind) const
    {
        auto write = [&]<class V>(const V& value) {
            if constexpr (computed<V>)
                value.visit(bind);
            else
                bind(value);
        };
        std::apply([&](const auto&... value) { (write(value), ...); }, values_);
        filter_.visit(bind);
    }
};

template<class DB, executable_mutation Query>
result<std::int64_t> dispatch_mutation(DB& db, const Query& query, mutation_description description)
{
    auto write = query_writer(query, Query::kind == crud_operation::update ? "update" : "erase");
    return execute_mutation(db, {description, write});
}

// A prepared UPDATE or upsert owns its action shape, never its operands.
struct mutation_shape
{
    std::vector<std::size_t> assignments;
    std::vector<expression_node> predicate;
    std::vector<relationship_condition> relationships;
    std::vector<assignment_input> inputs;
    std::vector<relationship_condition> expressions;

    explicit mutation_shape(mutation_description d)
        : assignments(std::from_range, d.assignments), predicate(std::from_range, d.predicate),
          relationships(std::from_range, d.relationships), inputs(std::from_range, d.inputs),
          expressions(std::from_range, d.assignment_expressions) {}

    bool matches(mutation_description d) const
    {
        return std::ranges::equal(assignments, d.assignments) && std::ranges::equal(predicate, d.predicate)
            && std::ranges::equal(relationships, d.relationships) && std::ranges::equal(inputs, d.inputs)
            && std::ranges::equal(expressions, d.assignment_expressions);
    }
};

template<class Query, class Handle, class Projection = void>
class prepared_mutation
{
    Handle handle_;
    table_metadata table_;
    mutation_shape shape_;
    std::vector<projection_term> returning_;
    std::vector<value_storage> returning_programs_;

public:
    prepared_mutation(Handle&& handle, mutation_description d)
        : handle_(std::move(handle)), table_(d.table), shape_(d),
          returning_(std::from_range, d.returning),
          returning_programs_(snapshot_values(d.returning_expressions)) {}

    prepared_mutation(const prepared_mutation&) = delete;
    prepared_mutation& operator=(const prepared_mutation&) = delete;
    prepared_mutation(prepared_mutation&&) = default;
    prepared_mutation& operator=(prepared_mutation&&) = delete;

    result<mutation_description> check(const Query& query)
    {
        auto shape = query.describe(table_);
        if (!shape)
            return refql::unexpected(std::move(shape.error()));
        if (!shape_.matches(*shape))
            return refql::unexpected(mutation_error<Query::kind>("query shape differs from prepared operation"));
        return shape;
    }

    [[nodiscard]] result<std::int64_t> execute(const Query& query) requires std::is_void_v<Projection>
    {
        return check(query).and_then([&](auto shape) { return dispatch_mutation(handle_, query, shape); });
    }

    [[nodiscard]] auto execute(const returning_write<Query, Projection>& query) requires (!std::is_void_v<Projection>)
    {
        return returning_rows(query, [&](auto& write) {
            return collect_rows(handle_, query.projection, {}, write);
        });
    }

    template<std::same_as<memory_resource> Memory> requires (!std::is_void_v<Projection>)
    [[nodiscard]] auto execute(const returning_write<Query, Projection>& query, Memory memory)
    {
        return returning_rows(query, [&](auto& write) {
            return dispatch_pmr<retrieval::pmr_eager>(handle_, query.projection, select_description{}, write, memory);
        });
    }

private:
    auto returning_rows(const returning_write<Query, Projection>& query, auto collect)
    {
        auto write = query_writer(query, "returning");
        return check(query.command).and_then([&](auto) -> decltype(collect(write)) {
            if (!std::ranges::equal(returning_, query.fields())
                || !std::ranges::equal(returning_programs_, query.expressions(), &value_storage::matches))
                return refql::unexpected(mutation_error<Query::kind>("different RETURNING projection"));
            return collect(write);
        });
    }
};

template<bool Once = false, class DB, executable_mutation Query, class Projection>
auto prepare_mutation(DB& db, const returning_write<Query, Projection>& query)
{
    auto table = describe_table(db, std::type_identity<typename Query::entity_type>{});
    return query.command.describe(table).and_then([&](mutation_description description) {
        description.returning = query.fields();
        auto programs = query.expressions();
        description.returning_expressions = programs;
        auto prepare = [&]() -> decltype(prepare_mutation_handle(db, description)) {
            if (description.returning.empty())
                return refql::unexpected(mutation_error<Query::kind>("empty RETURNING projection"));
            return prepare_mutation_handle(db, description);
        };
        return prepare().transform([&](auto&& handle) {
            auto&& target = write_handle<Once>(handle);
            return prepared_mutation<Query, std::remove_cvref_t<decltype(target)>, Projection>(
                std::move(target), description);
        });
    });
}

template<class DB, executable_mutation Query>
auto prepare_mutation(DB& db, const Query& query)
{
    return query.describe(describe_table(db, std::type_identity<typename Query::entity_type>{}))
        .and_then([&](mutation_description description) {
            return prepare_mutation_handle(db, description).transform([&](auto&& handle) {
                return prepared_mutation<Query, std::remove_cvref_t<decltype(handle)>>(
                    std::move(handle), description);
            });
        });
}

} // namespace detail

/// Build a single-table UPDATE. Add assignments and either a predicate or all_rows().
template<table_entity T>
[[nodiscard]] auto update()
{
    return detail::mutation<T, crud_operation::update>({}, {});
}

/// Build a single-table DELETE. Add a predicate or explicitly request all_rows().
template<table_entity T>
[[nodiscard]] auto erase()
{
    return detail::mutation<T, crud_operation::erase>({}, {});
}

/// Build a mutable UPDATE with checked runtime column selection.
template<table_entity T>
[[nodiscard]] auto dynamic_update()
{
    return detail::dynamic_mutation<T, crud_operation::update>{};
}

/// Build a mutable DELETE with checked runtime predicates.
template<table_entity T>
[[nodiscard]] auto dynamic_erase()
{
    return detail::dynamic_mutation<T, crud_operation::erase>{};
}

template<class DB, detail::executable_mutation Q, class P>
[[nodiscard]] auto execute(DB& db, const detail::returning_write<Q, P>& query)
{
    return detail::prepare_mutation<true>(db, query).and_then([&](auto&& plan) { return plan.execute(query); });
}

template<class DB, detail::executable_mutation Q, class P> requires (Q::kind == crud_operation::update)
[[nodiscard]] auto prepare_update(DB& db, const detail::returning_write<Q, P>& query)
{
    return detail::prepare_mutation(db, query);
}

template<class DB, detail::executable_mutation Q, class P> requires (Q::kind == crud_operation::erase)
[[nodiscard]] auto prepare_erase(DB& db, const detail::returning_write<Q, P>& query)
{
    return detail::prepare_mutation(db, query);
}

/// Execute one statement and return its direct affected row count.
template<class DB, detail::executable_mutation Query>
[[nodiscard]] result<std::int64_t> execute(DB& db, const Query& query)
{
    auto shape = query.describe(describe_table(db, std::type_identity<typename Query::entity_type>{}));
    if (!shape)
        return refql::unexpected(std::move(shape.error()));
    return detail::dispatch_mutation(db, query, *shape);
}

template<class DB, detail::executable_mutation Query> requires (Query::kind == crud_operation::update)
[[nodiscard]] auto prepare_update(DB& db, const Query& query)
{
    return detail::prepare_mutation(db, query);
}

template<class DB, detail::executable_mutation Query> requires (Query::kind == crud_operation::erase)
[[nodiscard]] auto prepare_erase(DB& db, const Query& query)
{
    return detail::prepare_mutation(db, query);
}

} // namespace refql

#endif // REFQL_MUTATION_H
