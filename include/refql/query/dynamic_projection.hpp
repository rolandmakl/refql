#ifndef REFQL_DYNAMIC_PROJECTION_H
#define REFQL_DYNAMIC_PROJECTION_H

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
                return refql::unexpected(error{-1, -1,
                    "duplicate projection field: " + std::string(column.name()), "project"});
            seen[column.index()] = true;
            projection.fields_.push_back({column.column()});
        }
        if (projection.fields_.empty())
            return refql::unexpected(error{-1, -1, "empty projection", "project"});
        return projection;
    }

    std::span<const projection_term> fields() const & noexcept { return fields_; }
    std::span<const projection_term> fields() const && = delete;

    template<std::meta::info Member, class Role = unqualified>
        requires in_scope<field_expression<Member, Role>, Scope>
    [[nodiscard]] auto locate(field_expression<Member, Role> = {}) const
    {
        constexpr auto index = Scope::position_of(Scope::template resolve<Member, Role>());
        return locate_index<index>(index);
    }

    [[nodiscard]] auto locate(dynamic_field<T, Scope> field) const
    {
        return locate_index<std::variant_npos>(field.index());
    }

    template<class Reader>
    result<row_type> decode(const Reader& row) const
    {
        return decode_fields(row, fields_);
    }

private:
    template<class, class, class...> friend class dynamic_group_projection;
    using storage = std::vector<typename row_type::value_type>;
    std::vector<projection_term> fields_;

    dynamic_projection() = default;

    template<std::size_t Index>
    result<projection_slot<Scope, Index>> locate_index(std::size_t index) const
    {
        for (std::size_t i = 0; i < fields_.size(); ++i)
            if (Scope::position_of(fields_[i].column) == index)
                return projection_slot<Scope, Index>(index, i);
        return missing_field<Scope>(index);
    }

public:
    template<class Storage = storage, class Reader>
    static result<dynamic_row<T, Scope, Storage>> decode_fields(const Reader& row, std::span<const projection_term> fields,
                                                                typename Storage::allocator_type allocator = {})
    {
        dynamic_row<T, Scope, Storage> output(allocator);
        output.values_.reserve(fields.size());
        if (auto status = append_fields(output.values_, row, fields); !status)
            return refql::unexpected(std::move(status.error()));
        return output;
    }

    template<class Reader, class Storage>
    static result<void> append_fields(Storage& output, const Reader& row, std::span<const projection_term> fields)
    {
        // One checked decoder per persisted field, selected by source index.
        static constexpr auto decoders = []<std::size_t... I>(std::index_sequence<I...>) {
            return std::array{&append<Reader, Storage, I>...};
        }(std::make_index_sequence<Scope::columns.size()>{});

        int position = 0;
        for (auto field : fields) {
            auto status = decoders[Scope::position_of(field.column)](output, row, position++);
            if (!status)
                return status;
        }
        return {};
    }

    private:
    template<class Reader, class Storage, std::size_t Index>
    static result<void> append(Storage& output, const Reader& row, int position)
    {
        using field = selected_type<Scope, Index>;
        auto value = read_projected_value<typename field::owner_type, field::index, projected_type<Scope, field>>(
            row, position);
        if (!value)
            return refql::unexpected(std::move(value.error()));
        output.emplace_back(std::in_place_index<Index>, std::move(*value));
        return {};
    }
};

} // namespace refql::detail

#endif // REFQL_DYNAMIC_PROJECTION_H
