#ifndef REFQL_QUERY_JSON_H
#define REFQL_QUERY_JSON_H

#include <refql/json.hpp>
#include <refql/query/scalar.hpp>

namespace refql::detail {

template<class T> concept document_item = scalar_item<T> && owning_document<scalar_type_t<T>>;
template<class T> concept json_scalar = numeric_type<T> || std::same_as<T, bool> || std::same_as<T, std::string>;
template<class T> concept json_argument = json_scalar<scalar_type_t<T>> || owning_document<scalar_type_t<T>>
    || std::same_as<std::remove_cvref_t<T>, json_null_t>;

template<value_operation Op, class V, class D, class A = no_operand>
struct json_function : scalar_tag
{
    using value_type = V;
    static constexpr bool runtime_shape = true;
    D document;
    json_path path;
    [[no_unique_address]] A argument;

    template<class S> static consteval bool accepts()
    { return value_allowed<S, D>() && value_allowed<S, A>(); }

    template<class S> static consteval bool nullable()
    {
        return Op == value_operation::json_value || Op == value_operation::json_at ||
               Op == value_operation::json_array_length || nullable_value<S, D>() || nullable_value<S, A>();
    }

    constexpr std::size_t node_count() const
    {
        return scalar_size(document) + path.size() + 1 + (std::same_as<A, no_operand> ? 0 : scalar_size(argument));
    }

    template<class S>
    constexpr void emit(value_storage& storage) const
    {
        emit_value<S>(storage, document);
        path.visit([&](auto) { storage.nodes.push_back({value_operation::parameter, aggregate_input::text}); },
                   [&](int) { storage.nodes.push_back({value_operation::parameter, aggregate_input::i32}); });
        emit_value<S>(storage, argument);
        auto count = 1 + (path.valid() ? path.size() : 0) + !std::same_as<A, no_operand>;
        storage.nodes.push_back({Op, path.valid() ? scalar_domain<V>() : aggregate_input::none, {}, count});
    }

    void visit(auto& bind) const
    {
        visit_value(document, bind);
        path.visit([&](std::string_view key) { bind(std::string(key)); }, [&](int index) { bind(index); });
        visit_value(argument, bind);
    }
};

template<value_operation Op, class D, json_argument A>
constexpr auto json_change(D doc, json_path path, A&& a)
{
    auto input = [&] {
        if constexpr (std::same_as<std::remove_cvref_t<A>, json_null_t>) return json{"null"};
        else return scalar_operand<scalar_type_t<A>>(std::forward<A>(a));
    }();
    return json_function<Op, scalar_type_t<D>, D, decltype(input)>{
        {}, std::move(doc), std::move(path), std::move(input)};
}

} // namespace refql::detail

namespace refql {

template<detail::json_scalar T, detail::document_item D>
[[nodiscard]] constexpr auto json_value(D doc, json_path path = {})
{
    return detail::json_function<value_operation::json_value, T, D>{{}, std::move(doc), std::move(path), {}};
}

template<detail::document_item D>
[[nodiscard]] constexpr auto json_at(D doc, json_path path = {})
{
    return detail::json_function<value_operation::json_at, json, D>{{}, std::move(doc), std::move(path), {}};
}

template<detail::document_item D>
[[nodiscard]] constexpr auto json_exists(D doc, json_path path = {})
{
    return detail::json_function<value_operation::json_exists, bool, D>{{}, std::move(doc), std::move(path), {}};
}

template<detail::document_item D>
[[nodiscard]] constexpr auto json_type(D doc, json_path path = {})
{
    return detail::json_function<value_operation::json_type, json_kind, D>{{}, std::move(doc), std::move(path), {}};
}

template<detail::document_item D>
[[nodiscard]] constexpr auto json_is_null(D doc, json_path path = {})
{
    return detail::json_function<value_operation::json_is_null, bool, D>{{}, std::move(doc), std::move(path), {}};
}

template<detail::document_item D>
[[nodiscard]] constexpr auto json_array_length(D doc, json_path path = {})
{
    return detail::json_function<value_operation::json_array_length, std::int64_t, D>{{}, std::move(doc), std::move(path), {}};
}

template<detail::document_item D>
[[nodiscard]] constexpr auto json_remove(D doc, json_path path)
{
    return detail::json_function<value_operation::json_remove, detail::scalar_type_t<D>, D>{{}, std::move(doc), std::move(path), {}};
}

template<detail::document_item D, detail::json_argument A>
[[nodiscard]] constexpr auto json_set(D doc, json_path path, A&& value)
{
    return detail::json_change<value_operation::json_set>(std::move(doc), std::move(path), std::forward<A>(value));
}

template<detail::document_item D, detail::json_argument A>
[[nodiscard]] constexpr auto json_insert(D doc, json_path path, A&& value)
{
    return detail::json_change<value_operation::json_insert>(std::move(doc), std::move(path), std::forward<A>(value));
}

template<detail::document_item D, detail::json_argument A>
[[nodiscard]] constexpr auto json_replace(D doc, json_path path, A&& value)
{
    return detail::json_change<value_operation::json_replace>(std::move(doc), std::move(path), std::forward<A>(value));
}

template<detail::document_item D, detail::json_argument A>
[[nodiscard]] constexpr auto json_append(D doc, json_path path, A&& value)
{
    return detail::json_change<value_operation::json_append>(std::move(doc), std::move(path), std::forward<A>(value));
}

template<detail::document_item D, detail::json_argument A>
[[nodiscard]] constexpr auto json_array_insert(D doc, json_path path, A&& value)
{
    return detail::json_change<value_operation::json_array_insert>(std::move(doc), std::move(path), std::forward<A>(value));
}

template<detail::document_item D>
[[nodiscard]] constexpr auto to_jsonb(D doc)
{
    return detail::json_function<value_operation::json_convert, jsonb, D>{{}, std::move(doc), {}, {}};
}

template<detail::document_item D>
[[nodiscard]] constexpr auto to_json(D doc)
{
    return detail::json_function<value_operation::json_convert, json, D>{{}, std::move(doc), {}, {}};
}

} // namespace refql

#endif // REFQL_QUERY_JSON_H
