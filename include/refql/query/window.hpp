#ifndef REFQL_WINDOW_H
#define REFQL_WINDOW_H

#include <refql/query/reduction.hpp>
#include <refql/query/dynamic_field.hpp>

namespace refql {

namespace detail {

template<class I>
concept offset_integer = std::integral<I> && !std::same_as<I, bool>;

constexpr std::int64_t window_offset(offset_integer auto value)
{
    return std::in_range<std::int64_t>(value) ? static_cast<std::int64_t>(value) : -1;
}

struct boundary
{
    frame_edge edge = frame_edge::unspecified;
    std::int64_t offset = 0;
};

struct frame
{
    boundary first{};
    boundary last{};

    bool valid(window_kind kind) const
    {
        if (first.edge == frame_edge::unspecified)
            return last.edge == frame_edge::unspecified;
        if (kind != window_kind::aggregate && kind != window_kind::first_value
            && kind != window_kind::last_value && kind != window_kind::nth_value)
            return false;
        if (first.offset < 0 || last.offset < 0 || first.edge == frame_edge::unbounded_following
            || last.edge == frame_edge::unbounded_preceding || first.edge > last.edge)
            return false;
        if (first.edge != last.edge)
            return true;
        return first.edge == frame_edge::preceding ? first.offset >= last.offset : first.offset <= last.offset;
    }

    void visit(auto& bind) const
    {
        if (has_offset(first.edge))
            bind(first.offset);
        if (has_offset(last.edge))
            bind(last.offset);
    }
};

struct window_storage
{
    std::vector<relationship_condition> expressions;
    std::vector<sort_term> ordering;
};

template<class Keys, class Orders>
struct window_spec;

template<class... Keys, class... Orders>
struct window_spec<std::tuple<Keys...>, std::tuple<Orders...>> : window_specification
{
    frame rows{};
    std::tuple<Keys...> partition;
    std::tuple<Orders...> ordering;

    template<class... F> requires (sizeof...(F) > 0) && ((typed_field<F> || row_value<F>) && ...)
    [[nodiscard]] constexpr auto partition_by(this auto self, F... fields)
    {
        return window_spec<std::tuple<Keys..., F...>, std::tuple<Orders...>>{{}, self.rows,
            std::tuple_cat(std::move(self.partition), std::tuple{std::move(fields)...}), std::move(self.ordering)};
    }

    template<class... O> requires (sizeof...(O) > 0)
    [[nodiscard]] constexpr auto order_by(this auto self, O... orders)
    {
        return window_spec<std::tuple<Keys...>, std::tuple<Orders..., O...>>{{}, self.rows,
            std::move(self.partition), std::tuple_cat(std::move(self.ordering), std::tuple{std::move(orders)...})};
    }

    [[nodiscard]] constexpr auto rows_between(this auto self, boundary first, boundary last)
    {
        self.rows = {first, last};
        return self;
    }

    template<class Scope>
    static consteval auto terms()
    {
        std::size_t index = 0;
        [[maybe_unused]] auto key = [&]<class K>() -> column_ref {
            if constexpr (computed<K>) return {std::dynamic_extent, index++};
            else return projected_column<Scope, K>();
        };
        return std::array<column_ref, sizeof...(Keys)>{key.template operator()<Keys>()...};
    }

    template<class Scope>
    static consteval bool accepts()
    {
        if constexpr ((value_allowed<Scope, Keys>() && ...)) {
            constexpr auto keys = terms<Scope>();
            for (auto key : keys)
                if (std::ranges::count(keys, key) != 1) return false;
            [[maybe_unused]] auto valid = []<class O>() {
                if constexpr (requires { O::template term<Scope>(); })
                    return O::template term<Scope>().aggregate == aggregate_kind::none;
                else if constexpr (expression_order<O, Scope>)
                    return row_value<decltype(std::declval<O>().value)>;
                else return false;
            };
            return (valid.template operator()<Orders>() && ...);
        }
        return false;
    }

    void visit(auto& bind) const
    {
        std::apply([&](const auto&... k) { (visit_value(k, bind), ...); }, partition);
        auto add = [&](const auto& o) {
            if constexpr (requires { o.value; }) visit_value(o.value, bind);
        };
        std::apply([&](const auto&... o) { (add(o), ...); }, ordering);
        rows.visit(bind);
    }

    template<class Scope>
    void build_window(window_storage& storage) const
    {
        auto add = [&]<class K>(const K& key) {
            if constexpr (computed<K>) storage.expressions.push_back(bind_scalar<Scope>(key).shape);
        };
        std::apply([&](const auto&... k) { (add(k), ...); }, partition);
        [[maybe_unused]] auto make = [&]<class O>(const O& order) {
            if constexpr (expression_order<O, Scope>) {
                auto index = storage.expressions.size();
                add(order.value);
                return sort_term{{std::dynamic_extent, index}, order.direction};
            } else return O::template term<Scope>();
        };
        // Computed directions are runtime values. Keep the terms alive
        // alongside the window’s other query-owned nodes.
        if constexpr ((expression_order<Orders, Scope> || ...)) {
            auto& sorts = storage.ordering;
            sorts.reserve(sizeof...(Orders));
            std::apply([&](const auto&... o) { (sorts.push_back(make(o)), ...); }, ordering);
        }
    }

    template<class Arguments>
    struct window_bindings
    {
        frame rows;
        Arguments arguments;

        void visit(auto& bind) const { arguments.visit(bind); rows.visit(bind); }

        template<class Scope>
        window_description describe(const window_storage& storage) const
        {
            return window_spec::template describe_frame<Scope>(storage, rows);
        }
    };

    template<class O> static constexpr bool computed_order = requires(O o) { o.value; };

    auto take_binding() && requires ((runtime_scalar<Keys> || ...) || (computed_order<Orders> || ...))
    {
        [[maybe_unused]] auto value = []<class O>(O& order) {
            if constexpr (requires { order.value; }) return detail::take_binding(order.value);
            else return no_operand{};
        };
        auto keys = std::apply([](auto&... key) { return take_operands(key...); }, partition);
        auto sorts = std::apply([&](auto&... order) {
            return operand_pack<decltype(value(order))...>{{}, {value(order)...}};
        }, ordering);
        auto arguments = take_operands(keys, sorts);
        return window_bindings<decltype(arguments)>{rows, std::move(arguments)};
    }

    template<class Scope>
    window_description describe(const window_storage& storage) const
    {
        return describe_frame<Scope>(storage, rows);
    }

    template<class Scope>
    static window_description describe_frame(const window_storage& storage, frame rows)
    {
        static constexpr auto keys = terms<Scope>();
        if constexpr ((expression_order<Orders, Scope> || ...)) {
            return {keys, storage.ordering, rows.first.edge, rows.last.edge, storage.expressions};
        } else {
            static constexpr std::array<sort_term, sizeof...(Orders)> sorts{Orders::template term<Scope>()...};
            return {keys, sorts, rows.first.edge, rows.last.edge, storage.expressions};
        }
    }
};

template<class Scope, class Field>
class runtime_window : public window_specification
{
    std::vector<column_ref> keys_;
    std::vector<sort_term> order_;
    relationship_bindings partitions_, sorts_;

    static column_ref key(Field f) { return f.column(); }
    template<typed_field F> requires in_scope<F, Scope>
    static column_ref key(F) { return projected_column<Scope, F>(); }

    static sort_term order(typename Field::ordering o) { return o.term(); }
    template<class O> requires requires { O::template term<Scope>(); }
    static sort_term order(O) { return O::template term<Scope>(); }

    static decltype(auto) finish(auto&& self)
    {
        if constexpr (std::is_lvalue_reference_v<decltype(self)>)
            return (self);
        else
            return runtime_window(std::move(self));
    }

public:
    frame rows{};

    template<class... F> requires (sizeof...(F) > 0) && ((requires(F f) { key(f); } || (row_value<F> && value_allowed<Scope, F>())) && ...)
    decltype(auto) partition_by(this auto&& self, F... fields)
    {
        auto add = [&]<class K>(const K& k) {
            if constexpr (computed<K>) {
                self.keys_.push_back({std::dynamic_extent, self.partitions_.shapes.size()});
                self.partitions_.append(bind_scalar<Scope>(k));
            } else self.keys_.push_back(key(k));
        };
        (add(fields), ...);
        return finish(std::forward<decltype(self)>(self));
    }

    template<class... O> requires (sizeof...(O) > 0) && ((requires(O o) { order(o); } || expression_order<O, Scope>) && ...)
    decltype(auto) order_by(this auto&& self, O... orders)
    {
        auto add = [&]<class V>(const V& v) {
            if constexpr (expression_order<V, Scope>) {
                self.order_.push_back({{std::dynamic_extent, self.sorts_.shapes.size()}, v.direction});
                self.sorts_.append(bind_scalar<Scope>(v.value));
            } else self.order_.push_back(order(v));
        };
        (add(orders), ...);
        return finish(std::forward<decltype(self)>(self));
    }

    decltype(auto) rows_between(this auto&& self, boundary first, boundary last)
    {
        self.rows = {first, last};
        return finish(std::forward<decltype(self)>(self));
    }

    template<class S>
    static consteval bool accepts() { return std::derived_from<S, Scope>; }

    void visit(auto& bind) const
    {
        for (const auto& v : partitions_.values) bind(v);
        for (const auto& v : sorts_.values) bind(v);
        rows.visit(bind);
    }

    template<class S>
    void build_window(window_storage&)
    {
        // This projection owns the spec. Merge once, keeping the binders
        // in partition/order order and all child indexes relative to it.
        if (sorts_.shapes.empty()) return;
        if (partitions_.shapes.empty()) {
            partitions_.shapes = std::move(sorts_.shapes);
            return;
        }
        for (auto& order : order_)
            if (order.column.source_index == column_ref::computed)
                order.column.field_index += partitions_.shapes.size();
        partitions_.shapes.append_range(std::move(sorts_.shapes) | std::views::as_rvalue);
        sorts_.shapes = decltype(sorts_.shapes){};
    }

    template<class S>
    window_description describe(const window_storage&) const
    {
        return {keys_, order_, rows.first.edge, rows.last.edge, partitions_.shapes};
    }
};

struct window_tag {};

template<window_kind Kind, class Input, class Value, class Window, class Payload = no_operand>
struct window_expression : window_tag
{
    using value_type = Value;
    std::int64_t argument;
    Window spec;
    [[no_unique_address]] Payload payload{};
    static constexpr bool runtime_shape = !std::same_as<Payload, no_operand>;

    std::size_t node_count() const { return scalar_size(payload); }

    auto take_binding() &&
    {
        using bound = window_expression<Kind, Input, Value, decltype(detail::take_binding(spec)),
                                        decltype(detail::take_binding(payload))>;
        return bound{{}, argument, detail::take_binding(spec), detail::take_binding(payload)};
    }

    template<class S>
    void emit(value_storage& storage) const { payload.template emit<S>(storage); }

    template<class Scope>
    static consteval bool accepts()
    {
        if constexpr (!Window::template accepts<Scope>())
            return false;
        else if constexpr (programmed_aggregate<Payload>)
            return !grouped_scope<Scope> && Payload::template accepted<Scope>;
        else if constexpr (computed<Payload>)
            return Payload::template accepts<Scope>();
        else if constexpr (std::is_void_v<Input>)
            return true;
        else if constexpr (Kind == window_kind::aggregate && Input::kind == aggregate_kind::count_rows)
            return true;
        else if constexpr (in_scope<typename Input::field, Scope>)
            return allowed_column<Scope>(projected_column<Scope, typename Input::field>());
        return false;
    }

    template<class Scope>
    static consteval projection_term term()
    {
        projection_term t{};
        if constexpr (Kind == window_kind::aggregate)
            t = Input::template term<Scope>();
        else if constexpr (computed<Payload>)
            t.domain = scalar_domain<typename Payload::value_type>();
        else if constexpr (!std::is_void_v<Input>)
            t.column = projected_column<Scope, typename Input::field>();
        t.window = Kind;
        return t;
    }

    bool valid() const
    {
        constexpr bool positive = Kind == window_kind::nth_value || Kind == window_kind::ntile;
        return argument >= int(positive) && std::in_range<std::int32_t>(argument) && spec.rows.valid(Kind);
    }

    void visit(auto& bind) const
    {
        if constexpr (runtime_shape) payload.visit(bind);
        if constexpr (has_argument(Kind))
            bind(argument);
        spec.visit(bind);
    }
};

template<aggregate_kind Kind, class Input, class Filter>
template<std::derived_from<window_specification> W> requires (Kind != aggregate_kind::count_distinct)
auto reduction<Kind, Input, Filter>::over(this auto self, W window)
{
    return window_expression<window_kind::aggregate, reduction, output, W, reduction>{
        {}, 0, std::move(window), std::move(self)};
}

template<window_kind Kind, row_value T>
struct computed_navigation
{
    T value;
    std::int64_t argument = 0;

    template<std::derived_from<window_specification> W>
    [[nodiscard]] auto over(this auto self, W window)
    {
        using output = std::optional<typename T::value_type>;
        return window_expression<Kind, T, output, W, T>{
            {}, self.argument, std::move(window), std::move(self.value)};
    }
};

template<class T>
concept window_item = std::derived_from<T, window_tag>;

template<aggregate_kind Kind, class Field>
template<std::derived_from<window_specification> Window> requires (Kind != aggregate_kind::count_distinct)
auto aggregate_expression<Kind, Field>::over(Window window) const
{
    return window_expression<window_kind::aggregate, aggregate_expression, value_type, Window>{
        {}, 0, std::move(window)};
}

template<window_kind Kind, class Value = std::int64_t, class Input = void>
struct window_function
{
    std::int64_t argument = 0;

    template<std::derived_from<window_specification> W>
    [[nodiscard]] auto over(W spec) const
    {
        return window_expression<Kind, Input, Value, W>{{}, argument, std::move(spec)};
    }
};

template<class Field>
struct navigation_input
{
    using field = Field;
    static constexpr auto kind = aggregate_kind::none;
};

template<window_kind Kind, typed_field F>
using navigation = window_function<Kind, std::optional<typename F::value_type>, navigation_input<F>>;

} // namespace detail

[[nodiscard]] constexpr auto window()
{
    return detail::window_spec<std::tuple<>, std::tuple<>>{};
}

template<class Query>
[[nodiscard]] auto dynamic_window(const Query&)
{
    return detail::runtime_window<typename Query::scope_type, typename Query::field_type>{};
}

inline constexpr detail::boundary unbounded_preceding{frame_edge::unbounded_preceding};
inline constexpr detail::boundary current_row{frame_edge::current_row};
inline constexpr detail::boundary unbounded_following{frame_edge::unbounded_following};

[[nodiscard]] constexpr auto preceding(detail::offset_integer auto n)
{
    return detail::boundary{frame_edge::preceding, detail::window_offset(n)};
}

[[nodiscard]] constexpr auto following(detail::offset_integer auto n)
{
    return detail::boundary{frame_edge::following, detail::window_offset(n)};
}

[[nodiscard]] constexpr auto row_number() { return detail::window_function<window_kind::row_number>{}; }
[[nodiscard]] constexpr auto rank() { return detail::window_function<window_kind::rank>{}; }
[[nodiscard]] constexpr auto dense_rank() { return detail::window_function<window_kind::dense_rank>{}; }
[[nodiscard]] constexpr auto percent_rank() { return detail::window_function<window_kind::percent_rank, double>{}; }
[[nodiscard]] constexpr auto cume_dist() { return detail::window_function<window_kind::cume_dist, double>{}; }

[[nodiscard]] constexpr auto ntile(detail::offset_integer auto n)
{
    return detail::window_function<window_kind::ntile>{detail::window_offset(n)};
}

template<detail::typed_field F, detail::offset_integer I = int>
[[nodiscard]] constexpr auto lag(F, I offset = 1)
{
    return detail::navigation<window_kind::lag, F>{detail::window_offset(offset)};
}

template<detail::typed_field F, detail::offset_integer I = int>
[[nodiscard]] constexpr auto lead(F, I offset = 1)
{
    return detail::navigation<window_kind::lead, F>{detail::window_offset(offset)};
}

template<detail::typed_field F>
[[nodiscard]] constexpr auto first_value(F) { return detail::navigation<window_kind::first_value, F>{}; }

template<detail::typed_field F>
[[nodiscard]] constexpr auto last_value(F) { return detail::navigation<window_kind::last_value, F>{}; }

template<detail::typed_field F>
[[nodiscard]] constexpr auto nth_value(F, detail::offset_integer auto n)
{
    return detail::navigation<window_kind::nth_value, F>{detail::window_offset(n)};
}

template<detail::row_value T, detail::offset_integer I = int>
[[nodiscard]] auto lag(T value, I n = 1)
{
    return detail::computed_navigation<window_kind::lag, T>{std::move(value), detail::window_offset(n)};
}

template<detail::row_value T, detail::offset_integer I = int>
[[nodiscard]] auto lead(T value, I n = 1)
{
    return detail::computed_navigation<window_kind::lead, T>{std::move(value), detail::window_offset(n)};
}

template<detail::row_value T>
[[nodiscard]] auto first_value(T value)
{
    return detail::computed_navigation<window_kind::first_value, T>{std::move(value)};
}

template<detail::row_value T>
[[nodiscard]] auto last_value(T value)
{
    return detail::computed_navigation<window_kind::last_value, T>{std::move(value)};
}

template<detail::row_value T>
[[nodiscard]] auto nth_value(T value, detail::offset_integer auto n)
{
    return detail::computed_navigation<window_kind::nth_value, T>{std::move(value), detail::window_offset(n)};
}

} // namespace refql

#endif // REFQL_WINDOW_H
