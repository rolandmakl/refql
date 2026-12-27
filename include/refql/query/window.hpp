#ifndef REFQL_WINDOW_H
#define REFQL_WINDOW_H

#include <refql/query/aggregate.hpp>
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

template<class Keys, class Orders>
struct window_spec;

template<class... Keys, class... Orders>
struct window_spec<std::tuple<Keys...>, std::tuple<Orders...>> : window_specification
{
    frame rows{};

    template<typed_field... F> requires (sizeof...(F) > 0)
    [[nodiscard]] constexpr auto partition_by(F...) const
    {
        return window_spec<std::tuple<Keys..., F...>, std::tuple<Orders...>>{{}, rows};
    }

    template<class... O> requires (sizeof...(O) > 0)
    [[nodiscard]] constexpr auto order_by(O...) const
    {
        return window_spec<std::tuple<Keys...>, std::tuple<Orders..., O...>>{{}, rows};
    }

    [[nodiscard]] constexpr auto rows_between(boundary first, boundary last) const
    {
        return window_spec{{}, {first, last}};
    }

    template<class Scope>
    static consteval bool accepts()
    {
        if constexpr ((in_scope<Keys, Scope> && ...)
                      && (requires { Orders::template term<Scope>(); } && ...)) {
            constexpr std::array<column_ref, sizeof...(Keys)> keys{projected_column<Scope, Keys>()...};
            for (auto key : keys)
                if (!allowed_column<Scope>(key) || std::ranges::count(keys, key) != 1)
                    return false;
            return ((Orders::template term<Scope>().aggregate == aggregate_kind::none) && ...);
        }
        return false;
    }

    template<class Scope>
    window_description describe() const
    {
        static constexpr std::array<column_ref, sizeof...(Keys)> keys{projected_column<Scope, Keys>()...};
        static constexpr std::array<sort_term, sizeof...(Orders)> order{Orders::template term<Scope>()...};
        return {keys, order, rows.first.edge, rows.last.edge};
    }
};

template<class Scope, class Field>
class runtime_window : public window_specification
{
    std::vector<column_ref> keys_;
    std::vector<sort_term> order_;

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

    template<class... F> requires (sizeof...(F) > 0) && (requires(F f) { key(f); } && ...)
    decltype(auto) partition_by(this auto&& self, F... fields)
    {
        (self.keys_.push_back(key(fields)), ...);
        return finish(std::forward<decltype(self)>(self));
    }

    template<class... O> requires (sizeof...(O) > 0) && (requires(O o) { order(o); } && ...)
    decltype(auto) order_by(this auto&& self, O... orders)
    {
        (self.order_.push_back(order(orders)), ...);
        return finish(std::forward<decltype(self)>(self));
    }

    decltype(auto) rows_between(this auto&& self, boundary first, boundary last)
    {
        self.rows = {first, last};
        return finish(std::forward<decltype(self)>(self));
    }

    template<class S>
    static consteval bool accepts() { return std::derived_from<S, Scope>; }

    template<class S>
    window_description describe() const { return {keys_, order_, rows.first.edge, rows.last.edge}; }
};

struct window_tag {};

template<window_kind Kind, class Input, class Value, class Window>
struct window_expression : window_tag
{
    using value_type = Value;
    std::int64_t argument;
    Window spec;

    template<class Scope>
    static consteval bool accepts()
    {
        if constexpr (!Window::template accepts<Scope>())
            return false;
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
        if constexpr (has_argument(Kind))
            bind(argument);
        spec.rows.visit(bind);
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

} // namespace refql

#endif // REFQL_WINDOW_H
