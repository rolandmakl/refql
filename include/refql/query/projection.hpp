#ifndef REFQL_PROJECTION_H
#define REFQL_PROJECTION_H

#include <algorithm>
#include <array>
#include <initializer_list>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <utility>

#include <refql/detail/mapping.hpp>
#include <refql/error.hpp>
#include <refql/query/group_value.hpp>
#include <refql/query/dynamic_projection.hpp>
#include <refql/query/source.hpp>
#include <refql/query/window.hpp>

namespace refql {

// Own both the base query and the selection, including calculation operands.
template<class Query, class Projection>
    requires std::same_as<typename Query::entity_type, typename Projection::entity_type>
struct projected_query
{
    using entity_type = typename Query::entity_type;
    using row_type = typename Projection::row_type;
    using scope_type = typename Query::scope_type;

    Query base;
    [[no_unique_address]] Projection projection;

    template<class Edge> requires (scope_type::size == 1) && requires(Query q) { q.include(std::declval<Edge>()); }
    [[nodiscard]] auto include(this auto self, Edge edge)
    {
        return include_query(std::move(self), std::move(edge));
    }

    auto distinct(this auto self) requires requires { self.base.distinct(); }
    {
        auto base = std::move(self.base).distinct();
        return projected_query<decltype(base), Projection>{std::move(base), std::move(self.projection)};
    }
};

namespace detail {

// The same layout check works at constant evaluation and for runtime fields.
// Type identity includes custom codec types and tracks optionality separately.
template<class T>
inline constexpr char column_type_id = 0;

struct column_type
{
    const char* type;
    bool nullable;
};

template<class T>
constexpr column_type column_type_of{&column_type_id<typename unwrap_optional<T>::type>, is_optional<T>};

template<class R>
consteval auto record_types()
{
    std::array<column_type, entity_descriptor<R>::members.size()> out{};
    std::size_t n = 0;
    template for (constexpr auto member : entity_descriptor<R>::members) {
        using value = [:std::meta::type_of(member):];
        out[n++] = column_type_of<value>;
    }
    return out;
}

template<class T, class R = T>
struct record_projection
{
    using entity_type = T;
    using row_type = R;
    static constexpr std::span<const projection_term> fields() { return {}; }

    static auto make_decoder() { return record_decoder<R>{}; }
};

// Resolve persisted names in output order. Type identity includes optionality.
template<class T, class R>
consteval auto match_record()
{
    using source = entity_descriptor<T>;
    using output = entity_descriptor<R>;
    using terms = std::array<projection_term, output::members.size()>;
    terms fields{};
    std::array<bool, source::members.size()> used{};
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const auto name = output::names[i];
        if (std::ranges::count(source::names, name) != 1)
            return std::optional<terms>{};
        const auto found = std::ranges::find(source::names, name);
        const auto index = static_cast<std::size_t>(found - source::names.begin());
        if (used[index] || std::meta::type_of(source::members[index])
                            != std::meta::type_of(output::members[i]))
            return std::optional<terms>{};
        used[index] = true;
        fields[i] = {{0, index}};
    }
    return std::optional{fields};
}

template<class T, class R>
struct named_projection : record_projection<T, R>
{
    static constexpr auto output_names = entity_descriptor<R>::names;
    static constexpr std::span<const projection_term> fields()
    {
        static constexpr auto terms = *match_record<T, R>();
        return terms;
    }
};

template<class Item>
concept projection_item = count_item<Item> || typed_field<Item> || aggregate<Item> || computed<Item> || window_item<Item>;

template<class Scope, class Item>
struct selection;

template<class Scope, typed_field Field>
struct selection<Scope, Field>
{
    static constexpr bool accepted = [] {
        if constexpr (in_scope<Field, Scope>)
            return allowed_column<Scope>(projected_column<Scope, Field>());
        return false;
    }();
    static consteval projection_term term() { return {projected_column<Scope, Field>()}; }
    // Delay resolving the source until scope membership has been checked.
    static auto read(const auto& row, int position)
    {
        return read_projected_value<typename Field::owner_type, Field::index, projected_type<Scope, Field>>(
            row, position);
    }
};

template<class Scope, count_item Item>
struct selection<Scope, Item>
{
    static constexpr bool accepted = !grouped_scope<Scope>
        && Scope::template accepts<typename Item::parent_type, unqualified>();
    static consteval projection_term term()
    {
        constexpr auto source = Scope::template source_index<typename Item::parent_type, unqualified>();
        return {.column = {source, 0}, .related_count = true};
    }
    static auto read(const auto& row, int position) { return read_value<std::int64_t>(row, position); }
};

template<class Scope, class Item> requires row_value<Item> && (!count_item<Item>)
struct selection<Scope, Item>
{
    static constexpr bool accepted = value_allowed<Scope, Item>();
    static consteval projection_term term()
    {
        return {.domain = scalar_domain<typename Item::value_type>()};
    }
    using value = typename Item::value_type;
    using output = std::conditional_t<Item::template nullable<Scope>(), std::optional<value>, value>;
    static auto read(const auto& row, int position) { return read_value<output>(row, position); }
};

template<class Scope, class Item> requires (aggregate<Item> || window_item<Item>)
struct selection<Scope, Item>
{
    static constexpr bool accepted = [] {
        if constexpr (window_item<Item>)
            return Item::template accepts<Scope>();
        else
            return Item::template accepted<Scope>;
    }();
    static consteval projection_term term() { return Item::template term<Scope>(); }

    static consteval auto result_type()
    {
        if constexpr (programmed_aggregate<Item>) return std::type_identity<typename Item::output>{};
        else return std::type_identity<typename Item::value_type>{};
    }
    using output = typename decltype(result_type())::type;
    static auto read(const auto& row, int position)
    {
        return read_value<output>(row, position);
    }
};

template<class Scope, class Item>
consteval auto selection_type()
{
    if constexpr (computed<Item> && !count_item<Item>)
        return std::type_identity<typename selection<Scope, Item>::output>{};
    else if constexpr (count_item<Item> || aggregate<Item> || window_item<Item>)
        return std::type_identity<typename Item::value_type>{};
    else
        return std::type_identity<projected_type<Scope, Item>>{};
}

template<class Scope, class Item>
using output_type = typename decltype(selection_type<Scope, Item>())::type;

template<class Scope, class... Items>
consteval bool unique_terms()
{
    constexpr std::array terms{selection<Scope, Items>::term()...};
    for (auto term : terms) {
        // Window specifications and offsets can differ at runtime.
        if (term.computed() || term.related_count || term.window != window_kind::none)
            continue;
        if (std::ranges::count(terms, term) != 1)
            return false;
        if (term.aggregate == aggregate_kind::count_rows)
            continue;
        auto fields = Scope::sources[term.column.source_index].table.columns;
        auto name = fields[term.column.field_index].name;
        if (std::ranges::count(fields, name, &column_metadata::name) != 1)
            return false;
    }
    return true;
}

template<class Scope, class... Items>
concept valid_selection = (sizeof...(Items) > 0) && (projection_item<Items> && ...)
    && (grouped_scope<Scope> || ((typed_field<Items> || row_value<Items> || window_item<Items> || count_item<Items>) && ...) || (aggregate<Items> && ...))
    && (selection<Scope, Items>::accepted && ...) && (unique_terms<Scope, Items...>());

// Dynamic builders check runtime ordering before dispatch.
template<class Query, class... Items>
concept order_compatible = grouped_scope<typename Query::scope_type>
    || !(aggregate<Items> && ...) || !requires { Query::ordering; }
    || Query::ordering.empty();

// A runtime key row can occupy several leading columns. Decode the
// remaining typed expressions from their actual output positions.
template<class Scope, class Result, class First, class... Rest>
result<Result> decode_tuple(const auto& row, int position, auto&&... previous)
{
    auto value = selection<Scope, First>::read(row, position);
    if (!value)
        return refql::unexpected(std::move(value.error()));
    if constexpr (sizeof...(Rest) == 0)
        return Result{std::move(previous)..., std::move(*value)};
    else
        return decode_tuple<Scope, Result, Rest...>(row, position + 1,
                                                    std::move(previous)..., std::move(*value));
}

// Only expressions with parameters contribute runtime values to the SELECT list.
template<class Shape, class... Items>
struct projection_operands
{
    template<class I>
    static constexpr bool uses_program = !count_item<I> && (computed<I> || (window_item<I> && runtime_scalar<I>));

    // Resolve child references once, including for a typed suffix following
    // runtime-selected fields. Independent expressions retain binder order.
    static consteval auto terms()
    {
        std::array<projection_term, sizeof...(Items)> fields{selection<Shape, Items>::term()...};
        std::size_t value = 0, count = 0, window = 0;
        for (auto& field : fields) {
            if (field.related_count) field.value_index = sql::ast::index_of(count++);
            if (field.computed()) field.value_index = sql::ast::index_of(value++);
            if (field.window != window_kind::none) field.window_index = sql::ast::index_of(window++);
        }
        return fields;
    }

    static constexpr auto runtime_values = (std::size_t{} + ... + (uses_program<Items> && runtime_scalar<Items>));
    static constexpr auto windows = (std::size_t{} + ... + window_item<Items>);
    static constexpr auto counts = (std::size_t{} + ... + count_item<Items>);

    template<class U, std::size_t N>
    using slots = std::conditional_t<N == 0, std::type_identity<U>, std::array<U, N>>;
    [[no_unique_address]] slots<value_storage, runtime_values> values_;
    [[no_unique_address]] slots<window_storage, windows> windows_;
    [[no_unique_address]] slots<relationship_condition, counts> counts_;

    using bindings = std::tuple<decltype(take_binding(std::declval<Items&>()))...>;
    bindings items;

    // Finish the trees before consuming the operands. Bindings never
    // borrow a node address, so copying or moving a projection stays safe.
    projection_operands(std::tuple<Items...> input, std::pmr::memory_resource* resource = nullptr)
        : items(assemble(input, resource)) {}

private:
    bindings assemble(std::tuple<Items...>& input, std::pmr::memory_resource* resource)
    {
        if constexpr (runtime_values || windows || counts) {
            std::size_t runtime = 0, window = 0, count = 0;
            auto add = [&]<class I>(I& item) {
                if constexpr (uses_program<I> && runtime_scalar<I>) {
                    auto& target = values_[runtime++];
                    if (resource) target.nodes = value_program(*resource);
                    if constexpr (requires { std::move(item).template project_into<Shape>(target); })
                        std::move(item).template project_into<Shape>(target);
                    else {
                        target.nodes.reserve(scalar_size(item));
                        item.template emit<Shape>(target);
                    }
                }
                if constexpr (window_item<I>)
                    item.spec.template build_window<Shape>(windows_[window++]);
                if constexpr (count_item<I>)
                    counts_[count++] = std::move(item.relation.shape);
            };
            std::apply([&](auto&... item) { (add(item), ...); }, input);
        }
        if constexpr (std::same_as<bindings, std::tuple<Items...>>)
            return std::move(input);
        else
            return std::apply([](auto&... item) { return bindings{take_binding(item)...}; }, input);
    }

public:
    template<class I>
    static consteval value_description static_values()
    {
        value_storage storage;
        I{}.template emit<Shape>(storage);
        return std::define_static_array(storage.nodes);
    }

    auto describe_values() const requires (uses_program<Items> || ...)
    {
        std::array<value_description, (std::size_t{0} + ... + uses_program<Items>)> programs;
        std::size_t index = 0, runtime = 0;
        auto add = [&]<class I>() {
            if constexpr (uses_program<I>) {
                if constexpr (runtime_scalar<I>)
                    programs[index++] = values_[runtime++];
                else
                    programs[index++] = static_values<I>();
            }
        };
        (add.template operator()<Items>(), ...);
        return programs;
    }

    auto describe_windows() const requires (windows > 0)
    {
        std::array<window_description, windows> specs{};
        std::size_t n = 0;
        auto add = [&]<class I>(const I& item) {
            if constexpr (window_item<I>) {
                specs[n] = item.spec.template describe<Shape>(windows_[n]);
                ++n;
            }
        };
        std::apply([&](const auto&... item) { (add(item), ...); }, items);
        return specs;
    }

    bool valid_arguments() const requires (window_item<Items> || ...)
    {
        auto check = []<class I>(const I& item) {
            if constexpr (window_item<I>)
                return item.valid();
            return true;
        };
        return std::apply([&](const auto&... item) { return (check(item) && ...); }, items);
    }

    auto describe_counts() const requires (counts > 0)
    {
        return std::span<const relationship_condition>(counts_);
    }

    void visit(auto& bind) const requires ((computed<Items> || window_item<Items> || count_item<Items>) || ...)
    {
        auto operand = [&]<class I>(const I& item) {
            if constexpr (computed<I> || window_item<I> || count_item<I>)
                item.visit(bind);
        };
        std::apply([&](const auto&... item) { (operand(item), ...); }, items);
    }
};

template<class T, class Scope, class First, class... Rest>
struct positional_projection : projection_operands<Scope, First, Rest...>
{
    using entity_type = T;
    using values = std::tuple<output_type<Scope, First>, output_type<Scope, Rest>...>;
    using row_type = std::conditional_t<sizeof...(Rest) == 0, output_type<Scope, First>, values>;
    static constexpr auto terms = projection_operands<Scope, First, Rest...>::terms();
    static constexpr std::span<const projection_term> fields() { return terms; }

    static result<row_type> decode(const auto& row)
    {
        if constexpr (sizeof...(Rest) == 0)
            return selection<Scope, First>::read(row, 0);
        else
            return decode_tuple<Scope, row_type, First, Rest...>(row, 0);
    }
};

template<std::meta::info Member, class Item>
struct assignment
{
    static constexpr auto member = Member;
    using item = Item;
    [[no_unique_address]] Item value;
};

} // namespace detail

/// Assign a selected field or aggregate to a compatible member of the output record.
template<std::meta::info Output, detail::projection_item Item>
    requires detail::persisted_field<Output>
[[nodiscard]] constexpr auto into(Item value)
{
    return detail::assignment<Output, Item>{std::move(value)};
}

namespace detail {

template<class R, class Scope, class... Bindings>
consteval bool complete_mapping()
{
    constexpr auto members = entity_descriptor<R>::members;
    constexpr std::array targets{Bindings::member...};
    if (targets.size() != members.size())
        return false;
    for (auto member : members)
        if (std::ranges::count(targets, member) != 1)
            return false;
    return ((std::same_as<typename field_expression<Bindings::member>::member_type,
                          output_type<Scope, typename Bindings::item>>
             && std::is_move_assignable_v<output_type<Scope, typename Bindings::item>>) && ...);
}

// Decode in SELECT order. Output members can appear in any order and two
// source columns may have the same persisted name.
template<class T, class Scope, class R, class... Bindings>
struct mapped_projection : projection_operands<Scope, typename Bindings::item...>
{
    using entity_type = T;
    using row_type = R;
    using values = std::tuple<output_type<Scope, typename Bindings::item>...>;
    static constexpr std::array output_names{sql_name_of(Bindings::member)...};
    static constexpr auto terms = projection_operands<Scope, typename Bindings::item...>::terms();
    static constexpr std::span<const projection_term> fields() { return terms; }

    static result<R> decode(const auto& row) { return decode_as<R>(row); }

    template<class Output>
    static result<Output> decode_as(const auto& row, Output output = Output{})
    {
        int position = 0;
        result<void> status;
        auto assign = [&]<class Binding>() {
            if (!status)
                return;
            auto value = selection<Scope, typename Binding::item>::read(row, position++);
            if (!value) {
                status = refql::unexpected(std::move(value.error()));
                return;
            }
            if constexpr (std::same_as<Output, R>) {
                output.[:Binding::member:] = std::move(*value);
            } else {
                // A generated view has the persisted members in declaration order.
                constexpr auto index = field_expression<Binding::member>::index;
                constexpr auto field = record_descriptor<Output>::members[index];
                output.[:field:] = std::move(*value);
            }
        };
        (assign.template operator()<Bindings>(), ...);
        if (!status)
            return refql::unexpected(std::move(status.error()));
        return output;
    }
};

template<class T, class Scope>
struct runtime_distinct_count
{
    using entity_type = T;
    using row_type = std::int64_t;
    using values = std::tuple<row_type>;
    projection_term term;
    std::span<const projection_term> fields() const & { return {&term, 1}; }
    static auto decode(const auto& row) { return read_value<row_type>(row, 0); }
};

// Explicit object parameters capture the complete static or dynamic builder.
template<class T, class Scope>
struct typed_projectable
{
private:
    static std::pmr::memory_resource* resource(const auto& query)
    {
        if constexpr (requires { query.tree_resource(); }) return query.tree_resource();
        else return nullptr;
    }
    static constexpr bool computed_keys = requires { requires Scope::expressions; };
    template<class Item>
    using stored_item = std::conditional_t<computed_keys && row_value<Item>,
                                           grouped_value<Item>, Item>;

    template<class Item>
    static decltype(auto) store(const auto& query, Item& item)
    {
        if constexpr (std::same_as<stored_item<Item>, Item>) return std::move(item);
        else return grouped_value<Item>{{}, query.bind_group(item)};
    }

public:
    template<class... Items> requires valid_selection<Scope, Items...>
    [[nodiscard]] auto project(this auto self, Items... items)
        requires order_compatible<decltype(self), Items...>
    {
        using projection = positional_projection<T, Scope, stored_item<Items>...>;
        projection output{{{store(self, items)...}, resource(self)}};
        return projected_query<decltype(self), projection>{std::move(self), std::move(output)};
    }

    template<reflected_record R, std::meta::info... Members, class... Items>
        requires std::default_initializable<R> && (member_of<R, Members> && ...)
              && valid_selection<Scope, Items...>
              && (complete_mapping<R, Scope, assignment<Members, Items>...>())
    [[nodiscard]] auto project(this auto self, assignment<Members, Items>... mappings)
        requires order_compatible<decltype(self), Items...>
    {
        using projection = mapped_projection<T, Scope, R, assignment<Members, stored_item<Items>>...>;
        projection output{{{store(self, mappings.value)...}, resource(self)}};
        return projected_query<decltype(self), projection>{std::move(self), std::move(output)};
    }
};

// A single occurrence uses the original dynamic_field<T> and dynamic_row<T>.
// Joined selectors carry the whole ordered scope.
template<class T, class Scope>
using selection_scope_t = std::conditional_t<Scope::size == 1, single_scope<T, unqualified>, Scope>;

template<class T, class Role, class Scope = single_scope<T, Role>>
struct projectable : typed_projectable<T, Scope>
{
    using typed_projectable<T, Scope>::project;
    using entity_type = T;
    using row_type = T;
    using role_type = Role;
    using scope_type = Scope;

    using selection_scope = selection_scope_t<T, Scope>;
    using field_type = dynamic_field<T, selection_scope>;
    using runtime_projection = dynamic_projection<T, selection_scope>;

    [[nodiscard]] auto project(this auto self, runtime_distinct_count<T, selection_scope> count)
    {
        return projected_query<decltype(self), decltype(count)>{std::move(self), count};
    }

    [[nodiscard]] static auto resolve(std::string_view name) { return field_type::resolve(name); }

    [[nodiscard]] static auto resolve(std::size_t source, std::string_view name)
    {
        return field_type::resolve(source, name);
    }

    template<class Source> requires (Scope::template contains<Source>())
    [[nodiscard]] static auto resolve(Source, std::string_view name)
    {
        return field_type::resolve(Scope::template index_of<Source>(), name);
    }

    template<class V, class... Args> requires scalar_type_supported<number_type<V>>
    [[nodiscard]] static auto resolve_as(Args&&... args) -> result<resolved_scalar<selection_scope, V>>
    {
        auto field = resolve(std::forward<Args>(args)...);
        if (!field) return refql::unexpected(std::move(field.error()));
        return field->template as<V>();
    }

    template<std::meta::info Member> requires member_of<T, Member>
    [[nodiscard]] constexpr auto column() const
    {
        return source<T, Role>.template column<Member>();
    }

    template<reflected_record R>
        requires (Scope::size == 1) && (match_record<T, R>().has_value())
    [[nodiscard]] auto project(this auto self)
    {
        return projected_query<decltype(self), named_projection<T, R>>{std::move(self), {}};
    }

    template<std::ranges::input_range R>
        requires std::same_as<std::ranges::range_value_t<R>, field_type>
    [[nodiscard]] auto project(this auto self, R&& columns)
        -> result<projected_query<decltype(self), runtime_projection>>
    {
        auto selection = runtime_projection::make(std::forward<R>(columns));
        if (!selection)
            return refql::unexpected(std::move(selection.error()));
        return projected_query<decltype(self), runtime_projection>{
            std::move(self), std::move(*selection)};
    }

    template<class... More>
        requires (std::same_as<More, field_type> && ...)
    [[nodiscard]] auto project(this auto self, field_type first, More... rest)
    {
        return std::move(self).project(std::array{first, rest...});
    }

    [[nodiscard]] auto project(this auto self, std::initializer_list<field_type> columns)
    {
        return std::move(self).project(std::span{columns});
    }
};

} // namespace detail

template<class T, class Scope>
[[nodiscard]] auto count_distinct(dynamic_field<T, Scope> field)
{
    return detail::runtime_distinct_count<T, Scope>{{field.column(), aggregate_kind::count_distinct}};
}

} // namespace refql

#endif // REFQL_PROJECTION_H
