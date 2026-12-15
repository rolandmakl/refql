#pragma once

#include <algorithm>
#include <functional>
#include <initializer_list>

#include <refql/error.hpp>
#include <refql/query/field.hpp>

namespace refql {

template<reflected_record T>
class dynamic_field
{
    std::size_t index_;

    explicit dynamic_field(std::size_t index) : index_(index) {}

    // Only the matching branch evaluates the operand. The requires check
    // discards incompatible fields even when their C++ types repeat.
    template<class Make>
    result<dynamic_predicate<T>> dispatch(Make make) const
    {
        template for (constexpr auto member : entity_descriptor<T>::members) {
            constexpr auto f = field<member>;
            if (index_ == f.index) {
                if constexpr (requires { make(f); })
                    return dynamic_predicate<T>(make(f));
                else
                    return std::unexpected(error{-1, -1, "incompatible operation or operand for "
                        + std::string(name()), "dynamic_field"});
            }
        }
        std::unreachable();
    }

    template<class Op, class V>
    result<dynamic_predicate<T>> compare(V&& value) const
    {
        return dispatch([&](auto f) -> decltype(Op{}(f, std::forward<V>(value))) {
            return Op{}(f, std::forward<V>(value));
        });
    }

public:
    [[nodiscard]] static result<dynamic_field> resolve(std::string_view name)
    {
        constexpr auto& names = entity_descriptor<T>::names;
        auto found = std::ranges::find(names, name);
        if (found == names.end())
            return std::unexpected(error{-1, -1, "unknown persisted field", "resolve"});
        if (std::find(found + 1, names.end(), name) != names.end())
            return std::unexpected(error{-1, -1, "ambiguous persisted field", "resolve"});
        return dynamic_field(static_cast<std::size_t>(found - names.begin()));
    }

    [[nodiscard]] std::size_t index() const noexcept { return index_; }
    [[nodiscard]] std::string_view name() const noexcept { return entity_descriptor<T>::names[index_]; }
    [[nodiscard]] bool nullable() const noexcept { return entity_descriptor<T>::columns[index_].nullable; }

    class ordering
    {
        friend class dynamic_field;
        sort_term term_;
        explicit ordering(sort_term term) : term_(term) {}

    public:
        [[nodiscard]] sort_term term() const noexcept { return term_; }
    };

    [[nodiscard]] ordering ascending() const { return ordering({index_, sort_direction::ascending}); }
    [[nodiscard]] ordering descending() const { return ordering({index_, sort_direction::descending}); }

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
