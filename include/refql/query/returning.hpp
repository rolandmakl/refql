#ifndef REFQL_RETURNING_H
#define REFQL_RETURNING_H

#include <refql/query/execution.hpp>

namespace refql::detail {

// Keep a write and its decoder together. RETURNING is eager so the command
// finishes before the caller can start another operation on the connection.
template<class Write, class Projection>
struct returning_write
{
    using entity_type = typename Write::entity_type;
    using output = std::vector<typename Projection::row_type>;
    Write command;
    Projection projection;

    auto fields() const { return projection.fields(); }
};

template<class T>
struct returnable
{
    template<typed_field... Fields>
        requires valid_selection<single_scope<T, void>, Fields...>
    auto returning(this auto self, Fields... fields) requires (decltype(self)::ready)
    {
        auto query = select<T>().project(fields...);
        return returning_write{std::move(self), std::move(query.projection)};
    }

    template<reflected_record R> requires (match_record<T, R>().has_value())
    auto returning(this auto self) requires (decltype(self)::ready)
    {
        return returning_write{std::move(self), named_projection<T, R>{}};
    }

    template<std::ranges::input_range Range>
        requires std::same_as<std::ranges::range_value_t<Range>, dynamic_field<T>>
    auto returning(this auto self, Range&& fields) requires (decltype(self)::ready)
    {
        return select<T>().project(std::forward<Range>(fields)).transform([&](auto&& query) {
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
