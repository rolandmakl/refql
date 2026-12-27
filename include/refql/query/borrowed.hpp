#ifndef REFQL_BORROWED_H
#define REFQL_BORROWED_H

#include <functional>

#include <refql/query/projection.hpp>
#include <refql/result_set.hpp>
#include <refql/view.hpp>

namespace refql::detail {

// Adapt the typed projection decoder without making views ordinary codec
// values. Only the synchronous callback path can select borrowed storage.
template<class Row>
struct view_reader { const Row& row; };

template<class T, class Row>
result<view_value_t<T>> read_value(const view_reader<Row>& source, int index)
{
    if constexpr (std::same_as<T, view_value_t<T>>)
        return read_value<T>(source.row, index);
    else
        return read_view_value<T>(source.row, index);
}

template<class Projection>
concept typed_output = requires { Projection::fields(); };

template<typed_output Projection>
struct view_decoder
{
    using source = typename Projection::row_type;
    using row_type = view_t<source>;
    column_layout<source> columns;

    result<row_type> decode(const auto& row)
    {
        using entity = entity_descriptor<source>;
        if (!columns) {
            auto matched = resolve_columns(row, entity::names, [](std::string message) {
                return refql::unexpected(error{-1, -1, std::move(message), "for_each_view"});
            });
            if (!matched)
                return refql::unexpected(std::move(matched.error()));
            columns = *matched;
        }
        row_type output{};
        template for (constexpr auto i : std::views::iota(std::size_t{}, entity::members.size())) {
            auto value = read_projected_value<source, i>(view_reader{row}, (*columns)[i]);
            if (!value)
                return refql::unexpected(std::move(value.error()));
            constexpr auto member = record_descriptor<row_type>::members[i];
            output.[:member:] = std::move(*value);
        }
        return output;
    }
};

template<class T, class Scope, class First, class... Rest>
struct view_decoder<positional_projection<T, Scope, First, Rest...>>
{
    using first = view_value_t<output_type<Scope, First>>;
    using row_type = std::conditional_t<sizeof...(Rest) == 0, first,
        std::tuple<first, view_value_t<output_type<Scope, Rest>>...>>;

    static result<row_type> decode(const auto& row)
    {
        if constexpr (sizeof...(Rest) == 0)
            return selection<Scope, First>::read(view_reader{row}, 0);
        else
            return decode_tuple<Scope, row_type, First, Rest...>(view_reader{row}, 0);
    }
};

template<class T, class Scope, class R, class... Bindings>
struct view_decoder<mapped_projection<T, Scope, R, Bindings...>>
{
    using row_type = view_t<R>;

    static result<row_type> decode(const auto& row)
    {
        return mapped_projection<T, Scope, R, Bindings...>::template decode_as<row_type>(view_reader{row});
    }
};

template<class R>
concept view_action = std::same_as<R, void> || std::same_as<R, bool>
    || std::same_as<R, result<void>> || std::same_as<R, result<bool>>;

template<class Visitor, class Projection>
concept view_visitor = typed_output<Projection> && requires(Visitor& visit,
    const typename view_decoder<Projection>::row_type& row) {
    { std::invoke(visit, row) } -> view_action;
};

template<class Visitor, class Row>
result<bool> visit_view(Visitor& visit, const Row& row)
{
    using action = std::invoke_result_t<Visitor&, const Row&>;
    if constexpr (std::same_as<action, void>) {
        std::invoke(visit, row);
        return true;
    } else if constexpr (std::same_as<action, result<void>>) {
        return std::invoke(visit, row).transform([] { return true; });
    } else {
        return std::invoke(visit, row);
    }
}

// Keep the cursor private. next() cannot advance until the visitor returns.
// Reuse the same exhaustion, error and close handling as owning streams.
template<class Projection>
result<void> visit_rows(auto& db, select_description description, auto& write, auto& visit,
                        const auto&... options)
{
    auto cursor = open_select(db, {description, write}, options...);
    if (!cursor)
        return refql::unexpected(std::move(cursor.error()));
    using decoder = view_decoder<Projection>;
    using rows = result_set<typename decoder::row_type, typename decltype(cursor)::value_type, decoder>;
    rows input(std::move(*cursor), {});
    for (;;) {
        auto row = input.next();
        if (!row)
            return refql::unexpected(std::move(row.error()));
        if (!*row)
            return {};
        auto more = visit_view(visit, **row);
        if (!more) {
            (void)input.close();
            return refql::unexpected(std::move(more.error()));
        }
        if (!*more)
            return input.close();
    }
}

} // namespace refql::detail

#endif // REFQL_BORROWED_H
