#ifndef REFQL_RELATIONSHIP_OPERAND_H
#define REFQL_RELATIONSHIP_OPERAND_H

#include <refql/temporal.hpp>
#include <ranges>
#include <refql/query/scope.hpp>
#include <variant>
#include <vector>
#include <refql/error.hpp>
#include <refql/query/description.hpp>

namespace refql::detail {

// A dynamic outer query cannot name every possible child field in its
// operand variant. Preserve the exact scalar type for backend codec lookup.
struct relationship_parameter
{
    using scalar = std::variant<bool, signed char, unsigned char, short, unsigned short, int, unsigned,
        long, unsigned long, long long, unsigned long long, float, double, std::string, json, jsonb, json_kind,
        std::vector<std::byte>, std::chrono::sys_seconds, std::chrono::sys_days, time_of_day,
        std::chrono::sys_time<std::chrono::milliseconds>, std::chrono::sys_time<std::chrono::microseconds>,
        std::chrono::days, std::chrono::hours, std::chrono::minutes, std::chrono::seconds,
        std::chrono::milliseconds, std::chrono::microseconds>;
    scalar value;
    bool operator==(const relationship_parameter&) const = default;

    template<class Writer>
    friend result<void> bind_value(Writer& writer, int slot, const relationship_parameter& parameter)
    {
        return std::visit([&](const auto& v) -> result<void> {
            if constexpr (requires { bind_value(writer, slot, v); })
                return bind_value(writer, slot, v);
            else
                return refql::unexpected(error{-1, -1, "unsupported relationship operand", "bind"});
        }, parameter.value);
    }
};

// Expression types know their fixed contribution. A resolved runtime
// subtree reports its stored length without walking its nodes.
template<class Item>
constexpr std::size_t scalar_size(const Item& item)
{
    if constexpr (requires { item.node_count(); }) return item.node_count();
    else return 1;
}

// Owned by runtime projections and prepared snapshots.
struct value_storage
{
    value_program nodes;
    std::vector<relationship_condition> conditions;

    operator value_description() const { return {nodes, conditions}; }

    bool matches(value_description other) const
    {
        return std::ranges::equal(nodes, other.nodes) && std::ranges::equal(conditions, other.conditions);
    }
};

// Only a prepared handle needs to take ownership of borrowed trees.
inline std::vector<value_storage> snapshot_values(std::span<const value_description> values)
{
    std::vector<value_storage> result;
    result.reserve(values.size());
    for (auto program : values)
        result.push_back({value_program(program.nodes), {std::from_range, program.conditions}});
    return result;
}

struct bound_relationship
{
    relationship_condition shape;
    std::vector<relationship_parameter> values;

    void add_scalar(auto&& operand)
    {
        using value = std::remove_cvref_t<decltype(operand)>;
        using scalar = relationship_parameter::scalar;
        if constexpr (std::constructible_from<scalar, std::in_place_type_t<value>, decltype(operand)>)
            values.push_back({scalar{std::in_place_type<value>, std::forward<decltype(operand)>(operand)}});
        else
            shape.issue = relationship_issue::unsupported_operand;
    }

    void add(const auto& operand)
    {
        if constexpr (std::same_as<std::remove_cvref_t<decltype(operand)>, relationship_parameter>)
            values.push_back(operand);
        else if constexpr (owning_document<std::remove_cvref_t<decltype(operand)>>)
            add_scalar(document<std::remove_cvref_t<decltype(operand)>::binary, std::string>{operand.text()});
        else if constexpr (decimal_value<std::remove_cvref_t<decltype(operand)>>)
            add_scalar(operand.raw());
        else if constexpr (requires { relationship_operand(operand); })
            add_scalar(relationship_operand(operand));
        else
            add_scalar(operand);
    }

    void visit(auto& bind) const
    {
        for (const auto& value : values)
            bind(value);
    }
};

// Filters and ordering can carry a scalar program in the same position
// as a correlated subquery. Both own a heterogeneous list of parameters.
template<class Scope>
relationship_condition scalar_shape(const auto& item)
{
    value_storage storage;
    storage.nodes.reserve(scalar_size(item));
    item.template emit<Scope>(storage);
    relationship_condition result;
    result.test = relationship_test::scalar;
    result.scalar = std::move(storage.nodes);
    result.nested = std::move(storage.conditions);
    return result;
}

template<class Scope>
bound_relationship bind_scalar(const auto& item)
{
    bound_relationship result;
    result.shape = scalar_shape<Scope>(item);
    auto capture = [&](const auto& value) { result.add(value); };
    item.visit(capture);
    return result;
}

struct relationship_bindings
{
    std::vector<relationship_condition> shapes;
    std::vector<relationship_parameter> values;

    void append(bound_relationship relation)
    {
        shapes.push_back(std::move(relation.shape));
        values.append_range(std::move(relation.values) | std::views::as_rvalue);
    }
};

struct related_count_tag {};
template<class T> concept count_item = std::derived_from<T, related_count_tag>;

template<class Parent>
struct count_order
{
    using parent_type = Parent;
    bound_relationship relation;
    sort_direction direction;
};

template<class Order, class Scope>
concept relationship_order = requires(Order item) {
    typename Order::parent_type;
    requires std::same_as<Order, count_order<typename Order::parent_type>>;
    requires Scope::template accepts<typename Order::parent_type, unqualified>();
};

template<class T>
struct relationship_filters
{
    decltype(auto) where_has(this auto&& self, auto path)
    {
        return std::forward<decltype(self)>(self).where(relationship_filter<T>(std::move(path), relationship_test::exists));
    }

    decltype(auto) where_missing(this auto&& self, auto path)
    {
        return std::forward<decltype(self)>(self).where(relationship_filter<T>(std::move(path), relationship_test::missing));
    }
};

} // namespace refql::detail

#endif // REFQL_RELATIONSHIP_OPERAND_H
