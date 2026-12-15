#pragma once

#include <array>
#include <ranges>

#include <refql/query/dynamic_row.hpp>

namespace refql::detail {

// Output positions follow the SELECT list. Source indexes supply the declared
// member type and the persisted name for diagnostics on both projection paths.
template<class T, std::size_t Index>
auto read_projected_value(const auto& row, int position)
{
    auto value = read_value<member_at<T, Index>>(row, position);
    if (!value) {
        auto name = entity_descriptor<T>::names[Index];
        value.error().message = std::string(name) + ": " + value.error().message;
    }
    return value;
}

template<reflected_record T>
class dynamic_projection
{
public:
    using entity_type = T;
    using row_type = dynamic_row<T>;

    template<std::ranges::input_range R>
        requires std::same_as<std::ranges::range_value_t<R>, dynamic_field<T>>
    static result<dynamic_projection> make(R&& columns)
    {
        dynamic_projection projection;
        std::array<bool, entity_descriptor<T>::members.size()> seen{};
        for (dynamic_field<T> column : columns) {
            if (seen[column.index()])
                return std::unexpected(error{-1, -1,
                    "duplicate projection field: " + std::string(column.name()), "project"});
            seen[column.index()] = true;
            projection.fields_.push_back({column.index()});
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
        // One checked decoder per persisted field, selected by source index.
        static constexpr auto decoders = []<std::size_t... I>(std::index_sequence<I...>) {
            return std::array{&append<Reader, I>...};
        }(std::make_index_sequence<entity_descriptor<T>::members.size()>{});

        row_type output;
        output.values_.reserve(fields_.size());
        int position = 0;
        for (auto field : fields_) {
            auto status = decoders[field.field_index](output, row, position++);
            if (!status)
                return std::unexpected(std::move(status.error()));
        }
        return output;
    }

private:
    std::vector<projection_term> fields_;

    dynamic_projection() = default;

    template<class Reader, std::size_t Index>
    static result<void> append(row_type& output, const Reader& row, int position)
    {
        auto value = read_projected_value<T, Index>(row, position);
        if (!value)
            return std::unexpected(std::move(value.error()));
        output.values_.emplace_back(std::in_place_index<Index>, std::move(*value));
        return {};
    }
};

} // namespace refql::detail
