#ifndef REFQL_RETURNING_H
#define REFQL_RETURNING_H

#include <refql/query/execution.hpp>

namespace refql::detail {

// Only ephemeral write handles may be consumed. A backend can opt into
// combined execution and cleanup by ADL. Reusable plans keep their handle.
template<bool Once, class Handle>
decltype(auto) write_handle(Handle& handle)
{
    if constexpr (Once && requires { consume_write_handle(std::move(handle)); })
        return consume_write_handle(std::move(handle));
    else
        return std::move(handle);
}

// Keep a write and its decoder together. RETURNING is eager so the command
// finishes before the caller can start another operation on the connection.
template<class Write, class Projection>
struct returning_write
{
    using entity_type = typename Write::entity_type;
    using output = std::vector<typename Projection::row_type>;
    Write command;
    Projection projection;

    // Borrow the same trees as SELECT. Return views by value so no pointer
    // into the projection survives a move of the enclosing write.
    auto expressions() const
    {
        if constexpr (requires { projection.describe_values(); })
            return projection.describe_values();
        else
            return std::array<value_description, 0>{};
    }

    auto fields() const { return projection.fields(); }

    void visit(auto& bind) const
    {
        command.visit(bind);
        if constexpr (requires { projection.visit(bind); }) projection.visit(bind);
    }
};

template<class I>
concept returning_value = row_value<I> && !count_item<I>;

template<class T>
struct returnable
{
    template<class V>
    [[nodiscard]] static auto resolve_as(std::string_view name)
    {
        return select<T>().template resolve_as<V>(name);
    }

    template<class... Fields>
        requires ((typed_field<Fields> || returning_value<Fields>) && ...)
              && valid_selection<single_scope<T, void>, Fields...>
    auto returning(this auto self, Fields... fields) requires (decltype(self)::ready)
    {
        auto query = select<T>().project(std::move(fields)...);
        return returning_write{std::move(self), std::move(query.projection)};
    }

    template<reflected_record R, std::meta::info... Members, class... Items>
        requires (sizeof...(Items) > 0) && ((typed_field<Items> || returning_value<Items>) && ...)
              && requires(assignment<Members, Items>... mappings) { select<T>().template project<R>(mappings...); }
    auto returning(this auto self, assignment<Members, Items>... mappings) requires (decltype(self)::ready)
    {
        auto query = select<T>().template project<R>(std::move(mappings)...);
        return returning_write{std::move(self), std::move(query.projection)};
    }

    template<reflected_record R> requires (match_record<T, R>().has_value())
    auto returning(this auto self) requires (decltype(self)::ready)
    {
        return returning_write{std::move(self), named_projection<T, R>{}};
    }

    template<std::ranges::input_range Range, returning_value... Items>
        requires std::same_as<std::ranges::range_value_t<Range>, dynamic_field<T>>
              && (sizeof...(Items) == 0 || valid_selection<single_scope<T, void>, Items...>)
    auto returning(this auto self, Range&& fields, Items... items) requires (decltype(self)::ready)
    {
        return select<T>().project(std::forward<Range>(fields), std::move(items)...).transform([&](auto&& query) {
            return returning_write{std::move(self), std::move(query.projection)};
        });
    }

    template<class... Other> requires (std::same_as<Other, dynamic_field<T>> && ...)
    auto returning(this auto self, dynamic_field<T> first, Other... rest) requires (decltype(self)::ready)
    {
        return std::move(self).returning(std::array{first, rest...});
    }
};

} // namespace refql::detail

#endif // REFQL_RETURNING_H
