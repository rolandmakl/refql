#ifndef REFQL_PARTIAL_INSERT_H
#define REFQL_PARTIAL_INSERT_H

#include <refql/query/mutation.hpp>

namespace refql::detail {

template<class T, class F, class V>
concept insert_operand = typed_field<F> && in_scope<F, single_scope<T, void>>
    && (entity_descriptor<T>::columns[F::index].insertable())
    && (compatible_operand<typename F::value_type, V>
        || (is_optional<typename F::member_type>
            && (std::same_as<std::remove_cvref_t<V>, std::nullopt_t>
                || compatible_operand<typename F::member_type, V>)));

template<class T>
constexpr bool complete_insert(std::span<const std::size_t> columns)
{
    const auto& fields = entity_descriptor<T>::columns;
    for (std::size_t i = 0; i < fields.size(); ++i)
        if (fields[i].required() && !std::ranges::contains(columns, i)) return false;
    return true;
}

template<table_entity T, std::size_t... I>
struct partial_insert : returnable<T>
{
    using entity_type = T;
    static constexpr std::array<std::size_t, sizeof...(I)> columns{I...};
    static constexpr bool ready = complete_insert<T>(columns);
    std::tuple<member_at<T, I>...> values;

    template<class F, class V> requires insert_operand<T, F, V> && ((I != F::index) && ...)
    [[nodiscard]] auto set(this auto self, F, V&& value)
    {
        return partial_insert<T, I..., F::index>{{}, std::tuple_cat(std::move(self.values),
            std::tuple<typename F::member_type>{assignment_value<F>(std::forward<V>(value))})};
    }

    void visit(auto& bind) const
    {
        std::apply([&](const auto&... v) { (bind(v), ...); }, values);
    }

    auto describe(auto&, table_metadata table, auto run) const requires ready
    {
        return run(insert_description{table, columns});
    }
};

template<table_entity T>
class dynamic_partial_insert : public returnable<T>
{
    using value_type = decltype(assignment_types<T>(
        std::make_index_sequence<entity_descriptor<T>::members.size()>{}));
    std::vector<std::size_t> columns_;
    std::vector<value_type> values_;
    std::optional<error> error_;

    template<class F, class V>
    void append(V&& value)
    {
        if (error_) return;
        if (std::ranges::contains(columns_, F::index)) {
            error_ = error{-1, -1, "duplicate insert column", "insert"};
            return;
        }
        columns_.push_back(F::index);
        try {
            values_.emplace_back(std::in_place_index<F::index>, assignment_value<F>(std::forward<V>(value)));
        } catch (...) {
            columns_.pop_back();
            throw;
        }
    }

public:
    using entity_type = T;
    static constexpr bool ready = true;

    [[nodiscard]] static auto resolve(std::string_view name) { return dynamic_field<T>::resolve(name); }

    template<class F, class V> requires insert_operand<T, F, V>
    decltype(auto) set(this auto&& self, F, V&& value)
    {
        self.template append<F>(std::forward<V>(value));
        if constexpr (std::is_lvalue_reference_v<decltype(self)>) return (self);
        else return dynamic_partial_insert(std::move(self));
    }

    template<class V>
    [[nodiscard]] result<void> set(dynamic_field<T> field, V&& value) &
    {
        if (error_) return unexpected(*error_);
        auto status = field.template visit<void>([&]<class F>(F) -> result<void> {
            if constexpr (insert_operand<T, F, V>) {
                append<F>(std::forward<V>(value));
                if (error_) return unexpected(*error_);
                return {};
            } else {
                return unexpected(error{-1, -1, "invalid insert target or value for " + std::string(field.name()), "insert"});
            }
        });
        if (!status) error_ = status.error();
        return status;
    }

    template<class V>
    [[nodiscard]] result<void> set(std::string_view name, V&& value) &
    {
        if (error_) return unexpected(*error_);
        auto field = resolve(name);
        if (!field) {
            error_ = std::move(field.error());
            return unexpected(*error_);
        }
        return set(*field, std::forward<V>(value));
    }

    void visit(auto& bind) const
    {
        for (const auto& value : values_) std::visit(bind, value);
    }

    auto describe(auto&, table_metadata table, auto run) const
    {
        insert_description description{table, columns_};
        using R = decltype(run(description));
        if (error_) return R(unexpected(*error_));
        if (!complete_insert<T>(columns_))
            return R(unexpected(error{-1, -1, "missing required insert column", "insert"}));
        return run(description);
    }
};

} // namespace refql::detail

#endif // REFQL_PARTIAL_INSERT_H
