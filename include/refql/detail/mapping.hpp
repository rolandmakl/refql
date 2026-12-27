#ifndef REFQL_MAPPING_H
#define REFQL_MAPPING_H

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

#include <refql/error.hpp>
#include <refql/reflection/entity.hpp>
#include <refql/refql.hpp>

namespace refql::detail {

template<std::size_t N>
result<std::array<int, N>> resolve_columns(const auto& row,
                                           const std::array<std::string_view, N>& names,
                                           auto projection_error)
{
    auto count = row.column_count();
    if (!count)
        return refql::unexpected(std::move(count.error()));
    if (!std::cmp_equal(*count, N))
        return projection_error("expected " + std::to_string(N) + " columns, got "
                                + std::to_string(*count));

    std::array<int, N> columns;
    columns.fill(-1);
    for (int i = 0; i < *count; ++i) {
        auto name = row.column_name(i);
        if (!name)
            return refql::unexpected(std::move(name.error()));
        const auto field = names[i] == *name ? names.begin() + i : std::ranges::find(names, *name);
        if (field == names.end())
            return projection_error("unexpected column: " + std::string(*name));
        auto& index = columns[field - names.begin()];
        if (index != -1)
            return projection_error("duplicate column: " + std::string(*name));
        index = i;
    }
    return columns;
}

inline refql::unexpected<error> field_error(std::string_view name, error cause)
{
    cause.message = std::string(name) + ": " + cause.message;
    return refql::unexpected(std::move(cause));
}

template<class Writer, class T>
result<void> encode_record(Writer& stmt, const T& object)
{
    result<void> status;
    int parameter = 1;
    visit_columns(object, [&](std::string_view name, const auto& value) {
        if (!status)
            return;
        auto bound = bind_value(stmt, parameter++, value);
        if (!bound)
            status = field_error(name, std::move(bound.error()));
    });
    return status;
}

// Match the complete result shape by name, independently of SELECT order.
template<class T>
using column_layout = std::optional<std::array<int, entity_descriptor<T>::names.size()>>;

template<class T>
[[nodiscard]] result<T> decode_record(const auto& row, auto projection_error, column_layout<T>& columns)
{
    if (!columns) {
        auto matched = resolve_columns(row, entity_descriptor<T>::names, projection_error);
        if (!matched)
            return refql::unexpected(std::move(matched.error()));
        columns = *matched;
    }

    T object{};
    std::size_t field = 0;
    result<void> status;
    visit_columns(object, [&]<class Member>(std::string_view name, Member& value) {
        if (!status) REFQL_UNLIKELY
            return;
        auto decoded = read_value<Member>(row, (*columns)[field++]);
        if (!decoded) REFQL_UNLIKELY
            status = field_error(name, std::move(decoded.error()));
        else
            value = std::move(*decoded);
    });
    if (!status) REFQL_UNLIKELY
        return refql::unexpected(std::move(status.error()));
    return object;
}

// One decoder per execution. Only backends with stable result layouts opt in.
template<class T>
class record_decoder
{
    column_layout<T> columns_;

public:
    result<T> decode(const auto& row)
    {
        if constexpr (requires { read_mapped_record<T>(row, columns_); })
            return read_mapped_record<T>(row, columns_);
        else
            return read_record<T>(row);
    }
};

} // namespace refql::detail

#endif // REFQL_MAPPING_H
