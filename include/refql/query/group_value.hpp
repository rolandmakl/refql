#ifndef REFQL_GROUP_VALUE_H
#define REFQL_GROUP_VALUE_H

#include <refql/query/reduction.hpp>

namespace refql::detail {

// Compare both structure and operands. In particular, x % 2 and x % 3
// must never be treated as the same key even though their C++ types match.
struct computed_keys
{
    relationship_bindings bindings;
    std::vector<std::size_t> offsets;
    bool duplicate = false;

    void add(bound_relationship key)
    {
        for (std::size_t i = 0; i < offsets.size(); ++i) {
            if (key.shape.issue == relationship_issue::none && bindings.shapes[i] == key.shape
                && std::ranges::equal(key.values, std::span(bindings.values).subspan(offsets[i], key.values.size()))) {
                duplicate = true;
                break;
            }
        }
        offsets.push_back(bindings.values.size());
        bindings.append(std::move(key));
    }

    // A matched root can have a parent in the larger tree. Its incoming
    // edge and argument position are contextual, unlike its descendants.
    static bool matches(const value_program& key, std::span<const value_node> candidate)
    {
        if (key.empty() || candidate.back().links.width != key.size()) return false;
        auto root = candidate.back();
        root.links.parent = root.links.next = 0;
        root.odd = false;
        return root == key.back() && std::ranges::equal(candidate.first(key.size() - 1),
                                                        std::span(key).first(key.size() - 1));
    }

    // Replace complete key subtrees with references. The drivers render
    // references with the key's original placeholder numbers on every use.
    void reference(bound_relationship& expression) const
    {
        if (expression.shape.issue != relationship_issue::none) return;
        auto& nodes = expression.shape.scalar;
        auto& tests = expression.shape.nested;
        auto& values = expression.values;
        std::size_t test = 0, value = 0;
        for (std::size_t pos = 0; pos < nodes.size(); ++pos) {
            std::size_t match = offsets.size(), length = 0;
            for (std::size_t i = 0; i < offsets.size(); ++i) {
                const auto& key = bindings.shapes[i];
                auto parameters = key.parameters();
                if (key.issue != relationship_issue::none || key.scalar.size() <= length || key.scalar.size() > nodes.size() - pos
                    || key.nested.size() > tests.size() - test || parameters > values.size() - value)
                    continue;
                if (matches(key.scalar, std::span(nodes).subspan(pos, key.scalar.size()))
                    && std::ranges::equal(key.nested, std::span(tests).subspan(test, key.nested.size()))
                    && std::ranges::equal(std::span(bindings.values).subspan(offsets[i], parameters),
                                          std::span(values).subspan(value, parameters))) {
                    match = i;
                    length = key.scalar.size();
                }
            }
            if (length) {
                const auto& key = bindings.shapes[match];
                nodes[pos] = {value_operation::group_key, key.scalar.back().domain, {std::dynamic_extent, match}};
                nodes.erase(nodes.begin() + pos + 1, nodes.begin() + pos + length);
                tests.erase(tests.begin() + test, tests.begin() + test + key.nested.size());
                values.erase(values.begin() + value, values.begin() + value + key.parameters());
            } else if (nodes[pos].operation == value_operation::parameter)
                ++value;
            else if (nodes[pos].operation == value_operation::related_count
                     || nodes[pos].operation == value_operation::predicate || nodes[pos].operation == value_operation::reduction)
                value += tests[test++].parameters();
        }
    }
};

template<class Item>
struct grouped_value : scalar_tag
{
    bound_relationship expression;
    using value_type = typename Item::value_type;
    static constexpr bool runtime_shape = true;
    template<class S> static consteval bool accepts() { return value_allowed<S, Item>(); }
    template<class S> static consteval bool nullable() { return Item::template nullable<S>(); }
    std::size_t node_count() const { return expression.shape.scalar.size(); }

    template<class S> void emit(value_storage& storage) const
    {
        storage.nodes.assign_range(expression.shape.scalar);
        storage.conditions = expression.shape.nested;
    }

    template<class S> void project_into(value_storage& output) &&
    {
        auto& shape = expression.shape;
        if (output.nodes.resource() == shape.scalar.resource())
            output.nodes = std::move(shape.scalar);
        else
            output.nodes.assign_range(shape.scalar);
        output.conditions = std::move(shape.nested);
    }

    auto take_binding() && { return related_operands{{}, std::move(expression.values)}; }
    void visit(auto& bind) const { expression.visit(bind); }
};

} // namespace refql::detail

#endif // REFQL_GROUP_VALUE_H
