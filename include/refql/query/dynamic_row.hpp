#ifndef REFQL_DYNAMIC_ROW_H
#define REFQL_DYNAMIC_ROW_H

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

template<class T, class Scope, class Variant>
struct dynamic_access;

// Unlike predicate operands, result values retain the member's optionality.
template<class Scope, std::size_t Index>
using selected_type = typename scoped_field<Scope, Scope::columns[Index]>::type;

template<class Scope, std::size_t... I>
auto row_types(std::index_sequence<I...>) -> std::variant<projected_type<Scope, selected_type<Scope, I>>...>;

template<class Scope>
using row_variant = decltype(row_types<Scope>(std::make_index_sequence<Scope::columns.size()>{}));

template<std::size_t Index>
decltype(auto) selected_value(auto& value)
{
    if constexpr (Index == std::variant_npos)
        return (value);
    else
        return std::get<Index>(value);
}

} // namespace detail

/// A checked output position. Its identity survives projection reordering and query destruction.
template<class Scope, std::size_t Index = std::variant_npos>
class projection_slot
{
    template<reflected_record, class> friend class detail::dynamic_projection;
    template<class, class, class> friend struct detail::dynamic_access;
    std::size_t index_;
    std::size_t position_;

    projection_slot(std::size_t index, std::size_t position) : index_(index), position_(position) {}

public:
    using value_type = std::remove_reference_t<decltype(
        detail::selected_value<Index>(std::declval<detail::row_variant<Scope>&>()))>;

    [[nodiscard]] std::size_t index() const noexcept { return index_; }
    [[nodiscard]] std::size_t position() const noexcept { return position_; }
};

namespace detail {

template<class Scope>
refql::unexpected<error> missing_field(std::size_t index)
{
    auto column = Scope::columns[index];
    auto name = Scope::sources[column.source_index].table.columns[column.field_index].name;
    return refql::unexpected(error{-1, -1, "field was not selected: " + std::string(name), "get"});
}

// Owning rows and batch views share the same type checks and diagnostics.
// Only the strategy for finding the selected variant differs.
template<class T, class Scope, class Variant>
struct dynamic_access
{
    using entity_type = T;
    using value_type = Variant;
    template<std::size_t Index>
    using selected = std::remove_reference_t<decltype(selected_value<Index>(std::declval<Variant&>()))>;

    template<std::size_t Index>
    [[nodiscard]] auto get_ref(this auto&& self, projection_slot<Scope, Index> slot)
        -> result<std::reference_wrapper<const selected<Index>>>
        requires std::is_lvalue_reference_v<decltype(self)>
    {
        if (auto* value = self.find(slot.index(), slot.position()))
            return std::cref(selected_value<Index>(*value));
        return missing_field<Scope>(slot.index());
    }

    template<std::meta::info Member, class Role = unqualified>
        requires in_scope<field_expression<Member, Role>, Scope>
    [[nodiscard]] auto get_ref(this auto&& self, field_expression<Member, Role> = {})
        requires std::is_lvalue_reference_v<decltype(self)>
    {
        constexpr auto index = Scope::position_of(Scope::template resolve<Member, Role>());
        return self.get_ref(projection_slot<Scope, index>(index, std::variant_npos));
    }

    [[nodiscard]] auto get_ref(this auto&& self, dynamic_field<T, Scope> field)
        requires std::is_lvalue_reference_v<decltype(self)>
    {
        return self.get_ref(projection_slot<Scope>(field.index(), std::variant_npos));
    }

    template<std::size_t Index>
        requires std::copy_constructible<selected<Index>>
    [[nodiscard]] auto get(this const auto& self, projection_slot<Scope, Index> slot)
        -> result<selected<Index>>
    {
        if (auto* value = self.find(slot.index(), slot.position()))
            return selected_value<Index>(*value);
        return missing_field<Scope>(slot.index());
    }

    template<std::meta::info Member, class Role = unqualified>
        requires in_scope<field_expression<Member, Role>, Scope>
              && std::copy_constructible<projected_type<Scope, field_expression<Member, Role>>>
    [[nodiscard]] auto get(this const auto& self, field_expression<Member, Role> = {})
    {
        constexpr auto index = Scope::position_of(Scope::template resolve<Member, Role>());
        return self.get(projection_slot<Scope, index>(index, std::variant_npos));
    }

    [[nodiscard]] result<value_type> get(this const auto& self, dynamic_field<T, Scope> field)
        requires std::copy_constructible<value_type>
    {
        return self.get(projection_slot<Scope>(field.index(), std::variant_npos));
    }
};

} // namespace detail

template<reflected_record T, class Scope, class Storage> class dynamic_row_view;

template<reflected_record T, class Scope = detail::single_scope<T, detail::unqualified>,
         class Storage = std::vector<detail::row_variant<Scope>>>
class dynamic_row : public detail::dynamic_access<T, Scope, typename Storage::value_type>
{
public:
    using value_type = typename Storage::value_type;
    using access = detail::dynamic_access<T, Scope, value_type>;

    [[nodiscard]] std::size_t size() const noexcept { return values_.size(); }

    // The span follows SELECT order. Each variant index identifies the
    // persisted source field, even when two fields have the same type.
    [[nodiscard]] std::span<const value_type> values() const & noexcept { return values_; }
    std::span<const value_type> values() const && = delete;

    /// Move one selected value out of a disposable row.
    template<std::size_t Index>
    [[nodiscard]] auto take(projection_slot<Scope, Index> slot) &&
        -> result<typename access::template selected<Index>>
    {
        if (auto* value = find(slot.index(), slot.position()))
            return std::move(detail::selected_value<Index>(*value));
        return detail::missing_field<Scope>(slot.index());
    }

    template<std::meta::info Member, class Role = detail::unqualified>
        requires detail::in_scope<field_expression<Member, Role>, Scope>
    [[nodiscard]] auto take(field_expression<Member, Role> = {}) &&
        -> result<std::variant_alternative_t<Scope::position_of(Scope::template resolve<Member, Role>()), value_type>>
    {
        constexpr auto index = Scope::position_of(Scope::template resolve<Member, Role>());
        if (auto* value = find(index, std::variant_npos))
            return std::move(std::get<index>(*value));
        return detail::missing_field<Scope>(index);
    }

    [[nodiscard]] result<value_type> take(dynamic_field<T, Scope> selected) &&
    {
        if (auto* value = find(selected.index(), std::variant_npos))
            return std::move(*value);
        return detail::missing_field<Scope>(selected.index());
    }

private:
    friend class detail::dynamic_projection<T, Scope>;
    friend class dynamic_row_view<T, Scope, Storage>;
    friend struct detail::dynamic_access<T, Scope, value_type>;
    Storage values_;

    explicit dynamic_row(typename Storage::allocator_type allocator = {}) : values_(allocator) {}

    auto find(this auto& self, std::size_t index, std::size_t hint) noexcept -> decltype(&self.values_[0])
    {
        if (hint < self.values_.size() && self.values_[hint].index() == index)
            return &self.values_[hint];
        for (auto& value : self.values_)
            if (value.index() == index)
                return &value;
        return nullptr;
    }
};

} // namespace refql

#endif // REFQL_DYNAMIC_ROW_H
