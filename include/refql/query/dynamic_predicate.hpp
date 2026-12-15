#pragma once

#include <ranges>
#include <vector>

#include <refql/query/expression.hpp>
#include <refql/query/operand.hpp>

namespace refql {

template<reflected_record T>
class dynamic_predicate
{
    std::vector<expression_node> nodes_;
    std::vector<detail::operand_t<T>> operands_;

    dynamic_predicate() = default;

    template<reflected_record> friend class dynamic_select_query;

    void append(dynamic_predicate right, expression_op op)
    {
        for (auto& node : right.nodes_)
            if (node.operand_index)
                node.operand_index += operands_.size();
        operands_.append_range(std::move(right.operands_) | std::views::as_rvalue);
        nodes_.append_range(right.nodes_);
        nodes_.push_back({op});
    }

public:
    // Implicit conversion lets static predicates participate in mixed Boolean
    // expressions. The owner and operand types are checked before conversion.
    template<detail::predicate P>
        requires std::same_as<typename P::owner_type, T>
    dynamic_predicate(P predicate)
    {
        std::size_t slot = 0;
        P::describe(nodes_, slot);
        operands_.reserve(slot);
        auto store = [&](auto index, auto&& value) {
            operands_.emplace_back(std::in_place_index<decltype(index)::value>,
                                   std::forward<decltype(value)>(value));
        };
        std::move(predicate).visit(store);
    }

    template<std::size_t Index, class R>
        requires detail::operand_range<R, std::variant_alternative_t<Index, detail::operand_t<T>>>
    static dynamic_predicate membership(R&& values)
    {
        using value_type = std::variant_alternative_t<Index, detail::operand_t<T>>;
        dynamic_predicate result;
        if constexpr (std::ranges::sized_range<R>)
            result.operands_.reserve(std::ranges::size(values));
        for (auto&& value : values)
            result.operands_.emplace_back(std::in_place_index<Index>,
                detail::own_operand<value_type>(std::forward<decltype(value)>(value)));
        const auto count = result.operands_.size();
        result.nodes_.push_back({expression_op::in, Index, count ? 1u : 0u, count});
        return result;
    }

    friend dynamic_predicate operator&&(dynamic_predicate left, dynamic_predicate right)
    {
        left.append(std::move(right), expression_op::logical_and);
        return left;
    }

    friend dynamic_predicate operator||(dynamic_predicate left, dynamic_predicate right)
    {
        left.append(std::move(right), expression_op::logical_or);
        return left;
    }

    friend dynamic_predicate operator!(dynamic_predicate predicate)
    {
        predicate.nodes_.push_back({expression_op::logical_not});
        return predicate;
    }
};

} // namespace refql
