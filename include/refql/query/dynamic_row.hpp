#pragma once

#include <concepts>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include <refql/query/dynamic_field.hpp>

namespace refql {

namespace detail {

template<reflected_record T>
class dynamic_projection;

// Unlike predicate operands, result values retain the member's optionality.
template<class T, std::size_t... I>
auto row_types(std::index_sequence<I...>) -> std::variant<member_at<T, I>...>;

} // namespace detail

template<reflected_record T>
class dynamic_row
{
public:
    using entity_type = T;
    using value_type = decltype(detail::row_types<T>(
        std::make_index_sequence<entity_descriptor<T>::members.size()>{}));

    [[nodiscard]] std::size_t size() const noexcept { return values_.size(); }

    // The span follows SELECT order. Each variant index identifies the
    // persisted source field, even when two fields have the same type.
    [[nodiscard]] std::span<const value_type> values() const & noexcept { return values_; }
    std::span<const value_type> values() const && = delete;

    template<std::meta::info Member>
        requires detail::persisted_field<Member>
              && std::same_as<T, typename field_expression<Member>::owner_type>
              && std::copy_constructible<typename field_expression<Member>::member_type>
    [[nodiscard]] auto get() const -> result<typename field_expression<Member>::member_type>
    {
        constexpr auto index = field_expression<Member>::index;
        if (auto* value = find(index))
            return std::get<index>(*value);
        return missing(index);
    }

    [[nodiscard]] result<value_type> get(dynamic_field<T> selected) const
        requires std::copy_constructible<value_type>
    {
        if (auto* value = find(selected.index()))
            return *value;
        return missing(selected.index());
    }

private:
    friend class detail::dynamic_projection<T>;
    std::vector<value_type> values_;

    dynamic_row() = default;

    const value_type* find(std::size_t index) const noexcept
    {
        for (const auto& value : values_)
            if (value.index() == index)
                return &value;
        return nullptr;
    }

    static std::unexpected<error> missing(std::size_t index)
    {
        return std::unexpected(error{-1, -1,
            "field was not selected: " + std::string(entity_descriptor<T>::names[index]), "get"});
    }
};

} // namespace refql
