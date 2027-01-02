#ifndef REFQL_DYNAMIC_FIELD_H
#define REFQL_DYNAMIC_FIELD_H

#include <functional>
#include <initializer_list>
#include <optional>
#include <string_view>

#include <refql/error.hpp>
#include <refql/query/dynamic_arithmetic.hpp>
#include <refql/query/json.hpp>

namespace refql::detail {

// Runtime lookup can choose either document representation. The result
// of scalar extraction is independent of that choice.
template<class Scope>
struct resolved_document : scalar_tag
{
    using value_type = json;
    static constexpr bool runtime_shape = true;
    column_ref column;
    aggregate_input domain;
    template<class S> static consteval bool accepts() { return resolved_scalar<Scope, json>::template accepts<S>(); }
    template<class S> static consteval bool nullable() { return true; }
    constexpr std::size_t node_count() const { return 1; }
    template<class S> void emit(value_storage& storage) const
    { storage.nodes.push_back({value_operation::field, domain, column}); }
    void visit(auto&) const {}
};

template<class Scope>
struct dynamic_json_value
{
    resolved_document<Scope> source;
    json_path path;
    aggregate_input domain;

    template<json_scalar V>
    [[nodiscard]] auto as() const -> result<decltype(refql::json_value<V>(source, path))>
    {
        if (domain != scalar_domain<V>())
            return unexpected(error{-1, -1, "JSON scalar domain mismatch", "json_value"});
        return refql::json_value<V>(source, path);
    }
};

} // namespace refql::detail

namespace refql {

template<reflected_record T, class Scope = detail::single_scope<T, detail::unqualified>>
class dynamic_field : public detail::numeric_operations<Scope>
{
    using predicate_type = dynamic_predicate<T, typename Scope::template source_at<0>::role_type, Scope>;
    std::size_t index_;

    explicit dynamic_field(std::size_t index) : index_(index) {}

    // Only the matching branch evaluates the operand. The requires check
    // discards incompatible fields even when their C++ types repeat.
    template<class Make>
    result<predicate_type> dispatch(Make make) const
    {
        template for (constexpr auto column : Scope::columns) {
            constexpr auto f = typename detail::scoped_field<Scope, column>::type{};
            if (index_ == Scope::position_of(column)) {
                if constexpr (requires { predicate_type(make(f)); })
                    return predicate_type(make(f));
                else
                    return refql::unexpected(error{-1, -1, "incompatible operation or operand for "
                        + std::string(name()), "dynamic_field"});
            }
        }
        std::unreachable();
    }

    template<class Op, class V>
    result<predicate_type> compare(V&& value) const
    {
        if constexpr (std::same_as<std::remove_cvref_t<V>, dynamic_field>) {
            template for (constexpr auto column : Scope::columns) {
                if (value.column() == column)
                    return compare<Op>(typename detail::scoped_field<Scope, column>::type{});
            }
            std::unreachable();
        }
        return dispatch([&](auto f) -> decltype(Op{}(f, std::forward<V>(value))) {
            return Op{}(f, std::forward<V>(value));
        });
    }

    static result<dynamic_field> lookup(std::optional<std::size_t> source, std::string_view name)
    {
        std::optional<std::size_t> found;
        for (auto column : Scope::columns) {
            if (source && column.source_index != *source)
                continue;
            const auto& table = Scope::sources[column.source_index].table;
            if (table.columns[column.field_index].name != name)
                continue;
            if (found)
                return refql::unexpected(error{-1, -1, "ambiguous persisted field", "resolve"});
            found = Scope::position_of(column);
        }
        if (!found)
            return refql::unexpected(error{-1, -1, "unknown persisted field", "resolve"});
        return dynamic_field(*found);
    }

public:
    [[nodiscard]] static result<dynamic_field> resolve(std::string_view name)
    {
        return lookup({}, name);
    }

    [[nodiscard]] static result<dynamic_field> resolve(std::size_t source, std::string_view name)
    {
        if (source >= Scope::size)
            return refql::unexpected(error{-1, -1, "unknown query source", "resolve"});
        return lookup(source, name);
    }

    [[nodiscard]] std::size_t index() const noexcept { return index_; }
    [[nodiscard]] column_ref column() const noexcept { return Scope::columns[index_]; }
    [[nodiscard]] std::string_view name() const noexcept
    {
        auto c = column();
        return Scope::sources[c.source_index].table.columns[c.field_index].name;
    }
    [[nodiscard]] bool nullable() const noexcept
    {
        auto c = column();
        return Scope::nullability[c.source_index]
            || Scope::sources[c.source_index].table.columns[c.field_index].nullable;
    }

    /// Recover a typed token inside a constrained callback. Each supported
    /// branch must produce the same result, e.g. result<void> for set().
    template<class R, class Visitor>
    [[nodiscard]] result<R> visit(Visitor&& visitor) const
    {
        template for (constexpr auto column : Scope::columns) {
            using F = typename detail::scoped_field<Scope, column>::type;
            if (column == this->column()) {
                if constexpr (requires { { visitor(F{}) } -> std::convertible_to<result<R>>; })
                    return visitor(F{});
                return refql::unexpected(error{-1, -1, "incompatible field: " + std::string(name()), "visit"});
            }
        }
        std::unreachable();
    }

    [[nodiscard]] result<detail::dynamic_json_value<Scope>> json_value(json_path path, aggregate_input type) const
    {
        using enum aggregate_input;
        auto c = column();
        auto storage = Scope::sources[c.source_index].table.columns[c.field_index].document;
        if (storage == document_storage::none || !path.valid() ||
            !((type >= i8 && type <= real64) || type == text || type == boolean))
            return unexpected(error{-1, -1, "invalid document field, path or scalar domain", "json_value"});
        auto source = storage == document_storage::binary ? json_binary : json_text;
        return detail::dynamic_json_value<Scope>{{{}, c, source}, std::move(path), type};
    }

    template<detail::json_scalar V>
    [[nodiscard]] auto json_value(json_path path = {}) const
        -> decltype(std::declval<detail::dynamic_json_value<Scope>>().template as<V>())
    {
        auto expr = json_value(std::move(path), detail::scalar_domain<V>());
        if (!expr) return unexpected(std::move(expr.error()));
        return expr->template as<V>();
    }

    [[nodiscard]] result<dynamic_number<Scope>> numeric() const
    {
        return visit<dynamic_number<Scope>>([]<detail::arithmetic_field F>(F f) { return dynamic_number<Scope>(f); });
    }

    template<class V> requires detail::scalar_type_supported<detail::number_type<V>>
    [[nodiscard]] auto as() const -> result<detail::resolved_scalar<Scope, V>>
    {
        using value = detail::resolved_scalar<Scope, V>;
        return visit<value>([]<class F>(F f) requires std::constructible_from<value, F> { return value(f); });
    }

    [[nodiscard]] result<dynamic_number<Scope>> combine(value_operation op, auto rhs) const
    {
        auto expr = numeric();
        if (!expr) return refql::unexpected(std::move(expr.error()));
        return std::move(*expr).combine(op, std::move(rhs));
    }

    class ordering
    {
        friend class dynamic_field;
        sort_term term_;
        explicit ordering(sort_term term) : term_(term) {}

    public:
        [[nodiscard]] sort_term term() const noexcept { return term_; }
    };

    [[nodiscard]] ordering ascending() const { return ordering({column(), sort_direction::ascending}); }
    [[nodiscard]] ordering descending() const { return ordering({column(), sort_direction::descending}); }

    template<class V>
    [[nodiscard]] auto equal(V&& v) const { return compare<std::equal_to<>>(std::forward<V>(v)); }
    template<class V>
    [[nodiscard]] auto not_equal(V&& v) const { return compare<std::not_equal_to<>>(std::forward<V>(v)); }
    template<class V>
    [[nodiscard]] auto less(V&& v) const { return compare<std::less<>>(std::forward<V>(v)); }
    template<class V>
    [[nodiscard]] auto less_equal(V&& v) const { return compare<std::less_equal<>>(std::forward<V>(v)); }
    template<class V>
    [[nodiscard]] auto greater(V&& v) const { return compare<std::greater<>>(std::forward<V>(v)); }
    template<class V>
    [[nodiscard]] auto greater_equal(V&& v) const { return compare<std::greater_equal<>>(std::forward<V>(v)); }

    template<class A, class B>
    [[nodiscard]] auto between(A&& a, B&& b) const
    {
        return dispatch([&](auto f) -> decltype(f.between(std::forward<A>(a), std::forward<B>(b))) {
            return f.between(std::forward<A>(a), std::forward<B>(b));
        });
    }

    template<class V>
    [[nodiscard]] auto like(V&& value) const
    {
        return dispatch([&](auto f) -> decltype(f.like(std::forward<V>(value))) {
            return f.like(std::forward<V>(value));
        });
    }

    template<class V>
    [[nodiscard]] auto starts_with(V&& value) const
    {
        return dispatch([&](auto f) -> decltype(f.starts_with(std::forward<V>(value))) {
            return f.starts_with(std::forward<V>(value));
        });
    }

    template<class V>
    [[nodiscard]] auto ends_with(V&& value) const
    {
        return dispatch([&](auto f) -> decltype(f.ends_with(std::forward<V>(value))) {
            return f.ends_with(std::forward<V>(value));
        });
    }

    template<class V>
    [[nodiscard]] auto contains(V&& value) const
    {
        return dispatch([&](auto f) -> decltype(f.contains(std::forward<V>(value))) {
            return f.contains(std::forward<V>(value));
        });
    }

    [[nodiscard]] auto is_null() const { return equal(std::nullopt); }
    [[nodiscard]] auto is_not_null() const { return not_equal(std::nullopt); }

    template<class V> requires (!std::same_as<V, const char*>)
    [[nodiscard]] auto in(std::initializer_list<V> values) const
    {
        return dispatch([&](auto f) -> decltype(f.in(values)) { return f.in(values); });
    }

    [[nodiscard]] auto in(std::initializer_list<detail::text_array> values) const
    {
        // An untyped {} defaults to this overload. No elements need conversion.
        if (values.size() == 0)
            return dispatch([](auto f) { return f.in({}); });
        return dispatch([&](auto f) -> decltype(f.in(values)) { return f.in(values); });
    }

    template<std::ranges::input_range R>
    [[nodiscard]] auto in(R&& values) const
    {
        return dispatch([&](auto f) -> decltype(f.in(std::forward<R>(values))) {
            return f.in(std::forward<R>(values));
        });
    }
};

} // namespace refql

#endif // REFQL_DYNAMIC_FIELD_H
