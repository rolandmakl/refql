#ifndef REFQL_SQLITE_MAPPING_H
#define REFQL_SQLITE_MAPPING_H

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <refql/record_decoder.hpp>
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
refql::unexpected<error> projection_error(const std::string& message);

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

    status = refql::detail::encode_record(stmt, object);
    if (!status)
        (void)stmt.clear_bindings();
    return status;
}

template<mappable_record T>
[[nodiscard]] result<T> read_mapped_record(const row_view& row, refql::detail::column_layout<T>& columns)
{
    return refql::detail::decode_record<T>(row, detail::projection_error, columns);
}

template<mappable_record T>
[[nodiscard]] result<T> read_record(const row_view& row)
{
    refql::detail::column_layout<T> columns;
    return read_mapped_record<T>(row, columns);
}

// Borrow the current row only for the duration of a view callback.
template<class T>
[[nodiscard]] auto read_view_value(const row_view& row, int index)
{
    using value = typename refql::detail::unwrap_optional<T>::type;
    if constexpr (refql::detail::owning_document<value>) {
        using view = refql::detail::document<value::binary, std::string_view>;
        auto read = [&]() -> result<view> {
            return row.text(index).transform([](auto text) { return view(text); });
        };
        if constexpr (refql::detail::is_optional<T>) {
            return row.is_null(index).and_then([&](bool empty) -> result<std::optional<view>> {
                if (empty) return std::nullopt;
                return read().transform([](auto v) { return std::optional{v}; });
            });
        } else return read();
    } else {
        static_assert(std::same_as<value, std::string> || std::same_as<value, std::vector<std::byte>>);
        if constexpr (std::same_as<value, std::string>) {
            if constexpr (refql::detail::is_optional<T>)
                return row.nullable_text(index);
            else
                return row.text(index);
        } else {
            if constexpr (refql::detail::is_optional<T>)
                return row.nullable_blob(index);
            else
                return row.blob(index);
        }
    }
}

} // namespace refql::sqlite

#endif // REFQL_SQLITE_MAPPING_H
