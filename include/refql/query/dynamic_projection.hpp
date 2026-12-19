#pragma once

#include <array>
#include <ranges>

#include <refql/query/dynamic_row.hpp>

namespace refql::detail {

// Output positions follow the SELECT list. Source indexes supply the declared
// member type and the persisted name for diagnostics on both projection paths.
template<class T, std::size_t Index, class Value = member_at<T, Index>>
auto read_projected_value(const auto& row, int position)
{
    auto value = read_value<Value>(row, position);
    if (!value) {
        auto name = entity_descriptor<T>::names[Index];
        value.error().message = std::string(name) + ": " + value.error().message;
    }
    return value;
}

template<class T, class Scope, class... Aggregates>
class dynamic_group_projection;

template<reflected_record T, class Scope>
class dynamic_projection
{
public:
    using entity_type = T;
    using row_type = dynamic_row<T, Scope>;

    template<std::ranges::input_range R>
        requires std::same_as<std::ranges::range_value_t<R>, dynamic_field<T, Scope>>
    static result<dynamic_projection> make(R&& columns)
    {
        dynamic_projection projection;
        std::array<bool, Scope::columns.size()> seen{};
        if constexpr (std::ranges::sized_range<R>)
            projection.fields_.reserve(std::min<std::size_t>(std::ranges::size(columns), seen.size()));
        for (dynamic_field<T, Scope> column : columns) {
            if (seen[column.index()])
                return std::unexpected(error{-1, -1,
                    "duplicate projection field: " + std::string(column.name()), "project"});
            seen[column.index()] = true;
            projection.fields_.push_back({column.column()});
        }
        if (projection.fields_.empty())
            return std::unexpected(error{-1, -1, "empty projection", "project"});
        return projection;
    }

    std::span<const projection_term> fields() const & noexcept { return fields_; }
    std::span<const projection_term> fields() const && = delete;

    template<class Reader>
    result<row_type> decode(const Reader& row) const
    {
        return decode_fields(row, fields_);
    }

private:
    template<class, class, class...> friend class dynamic_group_projection;
    std::vector<projection_term> fields_;

    dynamic_projection() = default;

    template<class Reader>
    static result<row_type> decode_fields(const Reader& row, std::span<const projection_term> fields)
    {
        // One checked decoder per persisted field, selected by source index.
        static constexpr auto decoders = []<std::size_t... I>(std::index_sequence<I...>) {
            return std::array{&append<Reader, I>...};
        }(std::make_index_sequence<Scope::columns.size()>{});

        row_type output;
        output.values_.reserve(fields.size());
        int position = 0;
        for (auto field : fields) {
            auto status = decoders[Scope::position_of(field.column)](output, row, position++);
            if (!status)
                return std::unexpected(std::move(status.error()));
        }
        return output;
    }

    template<class Reader, std::size_t Index>
    static result<void> append(row_type& output, const Reader& row, int position)
    {
        using field = selected_type<Scope, Index>;
        auto value = read_projected_value<typename field::owner_type, field::index, projected_type<Scope, field>>(
            row, position);
        if (!value)
            return std::unexpected(std::move(value.error()));
        output.values_.emplace_back(std::in_place_index<Index>, std::move(*value));
        return {};
    }
};

} // namespace refql::detail
