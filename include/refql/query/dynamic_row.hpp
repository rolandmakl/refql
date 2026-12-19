#pragma once

#include <concepts>
#include <functional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include <refql/query/dynamic_field.hpp>

namespace refql {

namespace detail {

template<reflected_record T, class Scope>
class dynamic_projection;

// Unlike predicate operands, result values retain the member's optionality.
template<class Scope, std::size_t Index>
using selected_type = typename scoped_field<Scope, Scope::columns[Index]>::type;

template<class Scope, std::size_t... I>
auto row_types(std::index_sequence<I...>) -> std::variant<projected_type<Scope, selected_type<Scope, I>>...>;

} // namespace detail

template<reflected_record T, class Scope = detail::single_scope<T, detail::unqualified>>
class dynamic_row
{
public:
    using entity_type = T;
    using value_type = decltype(detail::row_types<Scope>(std::make_index_sequence<Scope::columns.size()>{}));

    [[nodiscard]] std::size_t size() const noexcept { return values_.size(); }

    // The span follows SELECT order. Each variant index identifies the
    // persisted source field, even when two fields have the same type.
    [[nodiscard]] std::span<const value_type> values() const & noexcept { return values_; }
    std::span<const value_type> values() const && = delete;

    template<std::meta::info Member, class Role = detail::unqualified>
        requires detail::in_scope<field_expression<Member, Role>, Scope>
              && std::copy_constructible<detail::projected_type<Scope, field_expression<Member, Role>>>
    [[nodiscard]] auto get(field_expression<Member, Role> = {}) const
        -> result<detail::projected_type<Scope, field_expression<Member, Role>>>
    {
        constexpr auto column = Scope::template resolve<Member, Role>();
        constexpr auto index = Scope::position_of(column);
        if (auto* value = find(index))
            return std::get<index>(*value);
        return missing(index);
    }

    [[nodiscard]] result<value_type> get(dynamic_field<T, Scope> selected) const
        requires std::copy_constructible<value_type>
    {
        if (auto* value = find(selected.index()))
            return *value;
        return missing(selected.index());
    }

    /// Borrow selected storage from a named row. Moving or destroying the row invalidates the reference.
    template<std::meta::info Member, class Role = detail::unqualified>
        requires detail::in_scope<field_expression<Member, Role>, Scope>
    [[nodiscard]] auto get_ref(this auto&& self, field_expression<Member, Role> = {})
        -> result<std::reference_wrapper<const detail::projected_type<Scope, field_expression<Member, Role>>>>
        requires std::is_lvalue_reference_v<decltype(self)>
    {
        constexpr auto index = Scope::position_of(Scope::template resolve<Member, Role>());
        if (auto* value = self.find(index))
            return std::cref(std::get<index>(*value));
        return missing(index);
    }

    [[nodiscard]] auto get_ref(this auto&& self, dynamic_field<T, Scope> selected)
        -> result<std::reference_wrapper<const value_type>>
        requires std::is_lvalue_reference_v<decltype(self)>
    {
        if (auto* value = self.find(selected.index()))
            return std::cref(*value);
        return missing(selected.index());
    }

    /// Move one selected value out of a disposable row.
    template<std::meta::info Member, class Role = detail::unqualified>
        requires detail::in_scope<field_expression<Member, Role>, Scope>
    [[nodiscard]] auto take(field_expression<Member, Role> = {}) &&
        -> result<detail::projected_type<Scope, field_expression<Member, Role>>>
    {
        constexpr auto index = Scope::position_of(Scope::template resolve<Member, Role>());
        if (auto* value = find(index))
            return std::move(std::get<index>(*value));
        return missing(index);
    }

    [[nodiscard]] result<value_type> take(dynamic_field<T, Scope> selected) &&
    {
        if (auto* value = find(selected.index()))
            return std::move(*value);
        return missing(selected.index());
    }

private:
    friend class detail::dynamic_projection<T, Scope>;
    std::vector<value_type> values_;

    dynamic_row() = default;

    auto find(this auto& self, std::size_t index) noexcept -> decltype(&self.values_[0])
    {
        for (auto& value : self.values_)
            if (value.index() == index)
                return &value;
        return nullptr;
    }

    static std::unexpected<error> missing(std::size_t index)
    {
        auto column = Scope::columns[index];
        auto name = Scope::sources[column.source_index].table.columns[column.field_index].name;
        return std::unexpected(error{-1, -1, "field was not selected: " + std::string(name), "get"});
    }
};

} // namespace refql
