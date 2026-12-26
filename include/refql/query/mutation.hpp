#ifndef REFQL_MUTATION_H
#define REFQL_MUTATION_H

#include <algorithm>
#include <array>
#include <tuple>
#include <variant>
#include <vector>

#include <refql/query/execution.hpp>

namespace refql {

namespace detail {

template<class T, class F, class V>
concept assignable_field = std::same_as<typename F::owner_type, T>
    && std::same_as<F, field_expression<F::member, typename F::role_type>>
    && (single_scope<T, void>::template accepts<T, typename F::role_type>())
    && (!entity_descriptor<T>::columns[F::index].primary_key)
    && (!entity_descriptor<T>::columns[F::index].generated)
    && (compatible_operand<typename F::value_type, V>
        || (is_optional<typename F::member_type>
            && (std::same_as<std::remove_cvref_t<V>, std::nullopt_t>
                || compatible_operand<typename F::member_type, V>)));

template<class F, class V>
typename F::member_type assignment_value(V&& value)
{
    if constexpr (std::same_as<std::remove_cvref_t<V>, std::nullopt_t>
                  || std::same_as<typename F::member_type, std::remove_cvref_t<V>>)
        return std::forward<V>(value);
    else
        return own_operand<typename F::value_type>(std::forward<V>(value));
}

// SET retains optional members so that NULL uses the member's own codec.
template<class T, std::size_t... I>
auto assignment_types(std::index_sequence<I...>) -> std::variant<member_at<T, I>...>;

template<class T>
struct mutation_base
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

template<class T, crud_operation Kind>
class dynamic_mutation : public mutation_base<T>
{
    using value_type = decltype(assignment_types<T>(
        std::make_index_sequence<entity_descriptor<T>::members.size()>{}));
    dynamic_select_query<T> filter_;
    std::vector<std::size_t> columns_;
    std::vector<value_type> values_;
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
        return std::unexpected(*error_);
    }

    template<std::size_t I>
    void append(member_at<T, I> value)
    {
        if (std::ranges::contains(columns_, I)) {
            error_ = mutation_error<Kind>("duplicate assignment");
            return;
        }
        columns_.push_back(I);
        values_.emplace_back(std::in_place_index<I>, std::move(value));
    }

public:
    static constexpr auto kind = Kind;
    static constexpr bool ready = true; // Validated at execution or preparation.

    dynamic_mutation() = default;

    template<std::size_t... I>
    explicit dynamic_mutation(dynamic_select_query<T> filter, bool all, std::index_sequence<I...>,
                              std::tuple<member_at<T, I>...>&& values)
        : filter_(std::move(filter)), all_(all)
    {
        columns_.reserve(sizeof...(I));
        values_.reserve(sizeof...(I));
        std::apply([&](auto&&... value) { (append<I>(std::move(value)), ...); }, std::move(values));
    }

    decltype(auto) where(this auto&& self, typename dynamic_select_query<T>::predicate_type predicate)
    {
        self.filter_.where(std::move(predicate));
        return finish(std::forward<decltype(self)>(self));
    }

    decltype(auto) all_rows(this auto&& self)
    {
        self.all_ = true;
        return finish(std::forward<decltype(self)>(self));
    }

    template<class F, class V> requires (Kind == crud_operation::update) && assignable_field<T, F, V>
    decltype(auto) set(this auto&& self, F, V&& value)
    {
        self.template append<F::index>(assignment_value<F>(std::forward<V>(value)));
        return finish(std::forward<decltype(self)>(self));
    }

    template<class V> requires (Kind == crud_operation::update)
    [[nodiscard]] result<void> set(dynamic_field<T> field, V&& value) &
    {
        if (error_)
            return std::unexpected(*error_);
        template for (constexpr auto member : entity_descriptor<T>::members) {
            using F = field_expression<member>;
            if (field.index() == F::index) {
                if constexpr (assignable_field<T, F, V>) {
                    append<F::index>(assignment_value<F>(std::forward<V>(value)));
                    if (error_)
                        return std::unexpected(*error_);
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

    result<mutation_description> describe(table_metadata table) const &
    {
        if (error_)
            return std::unexpected(*error_);
        if (columns_.size() != values_.size() || (Kind == crud_operation::update && columns_.empty()))
            return std::unexpected(mutation_error<Kind>("missing or incomplete assignments"));
        auto predicate = filter_.description().predicate;
        if (predicate.empty() != all_)
            return std::unexpected(mutation_error<Kind>("specify either a predicate or all_rows"));
        return mutation_description{table, Kind, columns_, predicate, all_};
    }

    void visit(auto& bind) const
    {
        for (const auto& value : values_)
            std::visit(bind, value);
        filter_.visit(bind);
    }
};

template<class T, crud_operation Kind, class Filter = select_query<T>, bool All = false, std::size_t... I>
class mutation : public mutation_base<T>
{
    Filter filter_;
    std::tuple<member_at<T, I>...> values_;
    static constexpr std::array<std::size_t, sizeof...(I)> columns_{I...};
    static constexpr bool filtered = !Filter::description.predicate.empty();

public:
    static constexpr auto kind = Kind;
    static constexpr bool ready = (All || filtered) && (Kind == crud_operation::erase || sizeof...(I) != 0);

    mutation(Filter filter, std::tuple<member_at<T, I>...> values)
        : filter_(std::move(filter)), values_(std::move(values)) {}

    [[nodiscard]] auto dynamic(this auto self)
    {
        return dynamic_mutation<T, Kind>(std::move(self.filter_).dynamic(), All,
                                         std::index_sequence<I...>{}, std::move(self.values_));
    }

    template<class F, class V>
        requires (Kind == crud_operation::update) && assignable_field<T, F, V> && ((I != F::index) && ...)
    [[nodiscard]] auto set(this auto self, F, V&& value)
    {
        auto added = std::tuple<typename F::member_type>{assignment_value<F>(std::forward<V>(value))};
        return mutation<T, Kind, Filter, All, I..., F::index>(
            std::move(self.filter_), std::tuple_cat(std::move(self.values_), std::move(added)));
    }

    template<class P> requires (!All) && predicate_for<P, single_scope<T, void>>
    [[nodiscard]] auto where(this auto self, P predicate)
    {
        auto filter = std::move(self.filter_).where(std::move(predicate));
        return mutation<T, Kind, decltype(filter), false, I...>(std::move(filter), std::move(self.values_));
    }

    [[nodiscard]] auto where(this auto self, typename dynamic_select_query<T>::predicate_type predicate)
        requires (!All)
    {
        return std::move(self).dynamic().where(std::move(predicate));
    }

    [[nodiscard]] auto all_rows(this auto self) requires (!filtered && !All)
    {
        return mutation<T, Kind, Filter, true, I...>(std::move(self.filter_), std::move(self.values_));
    }

    result<mutation_description> describe(table_metadata table) const
    {
        return mutation_description{table, Kind, columns_, Filter::description.predicate, All};
    }

    void visit(auto& bind) const
    {
        std::apply([&](const auto&... value) { (bind(value), ...); }, values_);
        filter_.visit(bind);
    }
};

template<class DB, executable_mutation Query>
result<std::int64_t> dispatch_mutation(DB& db, const Query& query, mutation_description description)
{
    auto write = query_writer(query, Query::kind == crud_operation::update ? "update" : "erase");
    return execute_mutation(db, {description, write});
}

template<class Query, class Handle>
class prepared_mutation
{
    Handle handle_;
    table_metadata table_;
    std::vector<std::size_t> assignments_;
    std::vector<expression_node> predicate_;

public:
    prepared_mutation(Handle&& handle, mutation_description d)
        : handle_(std::move(handle)), table_(d.table), assignments_(std::from_range, d.assignments),
          predicate_(std::from_range, d.predicate) {}

    prepared_mutation(const prepared_mutation&) = delete;
    prepared_mutation& operator=(const prepared_mutation&) = delete;
    prepared_mutation(prepared_mutation&&) = default;
    prepared_mutation& operator=(prepared_mutation&&) = delete;

    [[nodiscard]] result<std::int64_t> execute(const Query& query)
    {
        auto shape = query.describe(table_);
        if (!shape)
            return std::unexpected(std::move(shape.error()));
        if (!std::ranges::equal(assignments_, shape->assignments)
            || !std::ranges::equal(predicate_, shape->predicate))
            return std::unexpected(mutation_error<Query::kind>("query shape differs from prepared operation"));
        return dispatch_mutation(handle_, query, *shape);
    }
};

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
template<reflected_record T>
[[nodiscard]] auto update()
{
    return detail::mutation<T, crud_operation::update>({}, {});
}

/// Build a single-table DELETE. Add a predicate or explicitly request all_rows().
template<reflected_record T>
[[nodiscard]] auto erase()
{
    return detail::mutation<T, crud_operation::erase>({}, {});
}

/// Build a mutable UPDATE with checked runtime column selection.
template<reflected_record T>
[[nodiscard]] auto dynamic_update()
{
    return detail::dynamic_mutation<T, crud_operation::update>{};
}

/// Build a mutable DELETE with checked runtime predicates.
template<reflected_record T>
[[nodiscard]] auto dynamic_erase()
{
    return detail::dynamic_mutation<T, crud_operation::erase>{};
}

/// Execute one statement and return its direct affected row count.
template<class DB, detail::executable_mutation Query>
[[nodiscard]] result<std::int64_t> execute(DB& db, const Query& query)
{
    auto shape = query.describe(describe_table(db, std::type_identity<typename Query::entity_type>{}));
    if (!shape)
        return std::unexpected(std::move(shape.error()));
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
