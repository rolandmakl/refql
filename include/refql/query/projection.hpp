#pragma once

#include <algorithm>
#include <array>
#include <initializer_list>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <utility>

#include <refql/error.hpp>
#include <refql/query/dynamic_projection.hpp>

namespace refql {

// Own both the base query and the selection. Typed projections are empty.
template<class Query, class Projection>
    requires std::same_as<typename Query::entity_type, typename Projection::entity_type>
struct projected_query
{
    using entity_type = typename Query::entity_type;
    using row_type = typename Projection::row_type;

    Query base;
    [[no_unique_address]] Projection projection;
};

namespace detail {

template<class T, class R = T>
struct record_projection
{
    using entity_type = T;
    using row_type = R;
    static constexpr std::span<const projection_term> fields() { return {}; }

    static result<R> decode(const auto& row)
    {
        return read_record<R>(row);
    }
};

// Resolve persisted names in output order. Type identity includes optionality.
template<class T, class R>
consteval auto match_record()
{
    using source = entity_descriptor<T>;
    using output = entity_descriptor<R>;
    using terms = std::array<projection_term, output::members.size()>;
    terms fields{};
    std::array<bool, source::members.size()> used{};
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const auto name = output::names[i];
        if (std::ranges::count(source::names, name) != 1)
            return std::optional<terms>{};
        const auto found = std::ranges::find(source::names, name);
        const auto index = static_cast<std::size_t>(found - source::names.begin());
        if (used[index] || std::meta::type_of(source::members[index])
                            != std::meta::type_of(output::members[i]))
            return std::optional<terms>{};
        used[index] = true;
        fields[i] = {index};
    }
    return std::optional{fields};
}

template<class T, class R>
struct named_projection : record_projection<T, R>
{
    static constexpr std::span<const projection_term> fields()
    {
        static constexpr auto terms = *match_record<T, R>();
        return terms;
    }
};

template<class T, std::meta::info... Members>
consteval bool unique_fields()
{
    std::array<bool, entity_descriptor<T>::members.size()> used{};
    for (auto index : std::array{field_expression<Members>::index...}) {
        constexpr auto& names = entity_descriptor<T>::names;
        if (used[index] || std::ranges::count(names, names[index]) != 1)
            return false;
        used[index] = true;
    }
    return true;
}

template<class T, class First, class... Rest>
struct field_projection
{
    using entity_type = T;
    using values = std::tuple<typename First::member_type, typename Rest::member_type...>;
    using row_type = std::conditional_t<sizeof...(Rest) == 0, typename First::member_type, values>;
    static constexpr std::array terms{projection_term{First::index}, projection_term{Rest::index}...};
    static constexpr std::span<const projection_term> fields() { return terms; }

    // Keep each checked value alive until the tuple can be constructed.
    // Stop at the first error without default-constructing any field.
    static result<row_type> decode(const auto& row, auto&&... previous)
    {
        constexpr auto index = sizeof...(previous);
        auto value = read_projected_value<T, terms[index].field_index>(row, static_cast<int>(index));
        if constexpr (sizeof...(Rest) == 0) {
            return value;
        } else {
            if (!value)
                return std::unexpected(std::move(value.error()));
            if constexpr (index + 1 == terms.size())
                return row_type{std::move(previous)..., std::move(*value)};
            else
                return decode(row, std::move(previous)..., std::move(*value));
        }
    }
};

// Explicit object parameters capture the complete static or dynamic builder.
template<class T>
struct projectable
{
    using entity_type = T;
    using row_type = T;

    template<std::meta::info... Members>
        requires (sizeof...(Members) > 0)
              && (std::same_as<T, typename field_expression<Members>::owner_type> && ...)
              && (unique_fields<T, Members...>())
    [[nodiscard]] auto project(this auto self, field_expression<Members>...)
    {
        using projection = field_projection<T, field_expression<Members>...>;
        return projected_query<decltype(self), projection>{std::move(self), {}};
    }

    template<reflected_record R>
        requires (match_record<T, R>().has_value())
    [[nodiscard]] auto project(this auto self)
    {
        return projected_query<decltype(self), named_projection<T, R>>{std::move(self), {}};
    }

    template<std::ranges::input_range R>
        requires std::same_as<std::ranges::range_value_t<R>, dynamic_field<T>>
    [[nodiscard]] auto project(this auto self, R&& columns)
        -> result<projected_query<decltype(self), dynamic_projection<T>>>
    {
        auto selection = dynamic_projection<T>::make(std::forward<R>(columns));
        if (!selection)
            return std::unexpected(std::move(selection.error()));
        return projected_query<decltype(self), dynamic_projection<T>>{
            std::move(self), std::move(*selection)};
    }

    template<class... More>
        requires (std::same_as<More, dynamic_field<T>> && ...)
    [[nodiscard]] auto project(this auto self, dynamic_field<T> first, More... rest)
    {
        return std::move(self).project(std::array{first, rest...});
    }

    [[nodiscard]] auto project(this auto self, std::initializer_list<dynamic_field<T>> columns)
    {
        return std::move(self).project(std::span{columns});
    }
};

} // namespace detail
} // namespace refql
