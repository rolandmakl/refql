#pragma once

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <refql/reflection/entity.hpp>
#include <refql/sqlite/codec.hpp>

namespace refql::sqlite {

namespace detail {

// SQLite folds ASCII letters when comparing identifiers, even when quoted.
constexpr char fold_ascii(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

template<class T>
consteval bool distinct_column_names()
{
    constexpr auto names = entity_descriptor<T>::names;
    for (std::size_t i = 0; i < names.size(); ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            if (std::ranges::equal(names[i], names[j], {}, fold_ascii, fold_ascii))
                return false;
        }
    }
    return true;
}

template<class T>
consteval bool has_writable_codecs()
{
    static_assert(distinct_column_names<T>(), "refql: duplicate SQLite column name");
    template for (constexpr auto field : entity_descriptor<T>::members) {
        using member_type = [:std::meta::type_of(field):];
        if constexpr (!codable<member_type> || !std::is_move_assignable_v<member_type>)
            return false;
    }
    return true;
}

result<void> check_record_parameters(const statement& stmt, std::size_t count);
std::unexpected<error> projection_error(const std::string& message);

template<std::size_t N>
result<std::array<int, N>> resolve_columns(const row_view& row,
                                           const std::array<std::string_view, N>& names)
{
    auto count = row.column_count();
    if (!count)
        return std::unexpected(std::move(count.error()));
    if (!std::cmp_equal(*count, N))
        return projection_error("expected " + std::to_string(N) + " columns, got "
                                + std::to_string(*count));

    std::array<int, N> columns;
    columns.fill(-1);
    for (int i = 0; i < *count; ++i) {
        auto name = row.column_name(i);
        if (!name)
            return std::unexpected(std::move(name.error()));
        const auto field = std::ranges::find(names, *name);
        if (field == names.end())
            return projection_error("unexpected column: " + std::string(*name));
        auto& index = columns[field - names.begin()];
        if (index != -1)
            return projection_error("duplicate column: " + std::string(*name));
        index = i;
    }
    return columns;
}

inline std::unexpected<error> field_error(std::string_view name, error cause)
{
    cause.message = std::string(name) + ": " + cause.message;
    return std::unexpected(std::move(cause));
}

} // namespace detail

template<class T>
concept mappable_record = reflected_record<T> && std::default_initializable<T>
    && std::move_constructible<T> && detail::has_writable_codecs<T>();

// Bind the entire statement in declaration order. Execution remains explicit.
template<mappable_record T>
[[nodiscard]] result<void> bind_record(statement& stmt, const T& object)
{
    using descriptor = entity_descriptor<T>;
    auto status = detail::check_record_parameters(stmt, descriptor::names.size());
    if (!status)
        return status;

    int parameter = 1;
    visit_columns(object, [&](std::string_view name, const auto& value) {
        if (!status)
            return;
        auto bound = bind_value(stmt, parameter++, value);
        if (!bound)
            status = detail::field_error(name, std::move(bound.error()));
    });
    if (!status)
        (void)stmt.clear_bindings();
    return status;
}

// Match the complete result shape by name, independently of SELECT order.
template<mappable_record T>
[[nodiscard]] result<T> read_record(const row_view& row)
{
    auto columns = detail::resolve_columns(row, entity_descriptor<T>::names);
    if (!columns)
        return std::unexpected(std::move(columns.error()));

    T object{};
    std::size_t field = 0;
    result<void> status;
    visit_columns(object, [&]<class Member>(std::string_view name, Member& value) {
        if (!status)
            return;
        auto decoded = read_value<Member>(row, (*columns)[field++]);
        if (!decoded)
            status = detail::field_error(name, std::move(decoded.error()));
        else
            value = std::move(*decoded);
    });
    if (!status)
        return std::unexpected(std::move(status.error()));
    return object;
}

} // namespace refql::sqlite
