#ifndef REFQL_DYNAMIC_GROUP_H
#define REFQL_DYNAMIC_GROUP_H

#include <refql/query/projection.hpp>

namespace refql {

// Expand the runtime keys in GROUP BY order as one owning dynamic_row.
struct group_keys_t {};
inline constexpr group_keys_t group_keys{};

namespace detail {

template<class T, class Scope, class... Aggregates>
class dynamic_group_projection : public projection_operands<Scope, Aggregates...>
{
    using keys = dynamic_projection<T, selection_scope_t<T, Scope>>;
    using key_row = typename keys::row_type;
    std::vector<projection_term> fields_;

public:
    using entity_type = T;
    using row_type = std::conditional_t<sizeof...(Aggregates) == 0, key_row,
        std::tuple<key_row, output_type<Scope, Aggregates>...>>;

    explicit dynamic_group_projection(std::span<const column_ref> grouping, Aggregates... terms)
        : projection_operands<Scope, Aggregates...>{{std::move(terms)...}}
    {
        fields_.reserve(grouping.size() + sizeof...(Aggregates));
        for (auto column : grouping)
            fields_.push_back({column});
        fields_.append_range(projection_operands<Scope, Aggregates...>::terms());
    }

    explicit dynamic_group_projection(keys&& prefix, Aggregates... terms)
        : projection_operands<Scope, Aggregates...>{{std::move(terms)...}}, fields_(std::move(prefix.fields_))
    {
        fields_.reserve(fields_.size() + sizeof...(Aggregates));
        fields_.append_range(projection_operands<Scope, Aggregates...>::terms());
    }

    std::span<const projection_term> fields() const & noexcept { return fields_; }
    std::span<const projection_term> fields() const && = delete;

    result<row_type> decode(const auto& row) const
    {
        auto count = fields_.size() - sizeof...(Aggregates);
        auto key = keys::decode_fields(row, fields().first(count));
        if constexpr (sizeof...(Aggregates) == 0) {
            return key;
        } else {
            if (!key)
                return refql::unexpected(std::move(key.error()));
            return decode_tuple<Scope, row_type, Aggregates...>(row, static_cast<int>(count), std::move(*key));
        }
    }
};

} // namespace detail
} // namespace refql

#endif // REFQL_DYNAMIC_GROUP_H
