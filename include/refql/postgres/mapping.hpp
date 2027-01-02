#ifndef REFQL_POSTGRES_MAPPING_H
#define REFQL_POSTGRES_MAPPING_H

#include <refql/record_decoder.hpp>
#include <refql/postgres/codec.hpp>

namespace refql::postgres {

namespace detail {

template<class T>
consteval bool check_members()
{
    using descriptor = entity_descriptor<T>;
    for (auto name : descriptor::names) {
        if (name.size() > 63 || std::ranges::count(descriptor::names, name) != 1)
            return false;
    }
    template for (constexpr auto field : descriptor::members) {
        using member = [:std::meta::type_of(field):];
        if constexpr (!bindable<member> || !std::is_move_assignable_v<member>)
            return false;
    }
    return true;
}

} // namespace detail

template<class T>
concept mappable_record = reflected_record<T> && std::default_initializable<T>
    && std::move_constructible<T> && detail::check_members<T>();

template<mappable_record T>
[[nodiscard]] result<void> bind_record(parameter_list& params, const T& object)
{
    if (params.size())
        return codec_error("bind_record needs an empty parameter list");
    params.reserve(entity_descriptor<T>::names.size());
    auto status = refql::detail::encode_record(params, object);
    if (!status)
        params.clear();
    return status;
}

template<mappable_record T>
[[nodiscard]] result<T> read_mapped_record(const row_view& row, refql::detail::column_layout<T>& columns)
{
    return refql::detail::decode_record<T>(row, codec_error, columns);
}

template<mappable_record T>
[[nodiscard]] result<T> read_record(const row_view& row)
{
    refql::detail::column_layout<T> columns;
    return read_mapped_record<T>(row, columns);
}

// Check the original OID and binary format before exposing the current result's bytes.
template<class T>
[[nodiscard]] auto read_view_value(const row_view& row, int index)
{
    using value = typename refql::detail::unwrap_optional<T>::type;
    if constexpr (refql::detail::owning_document<value>) {
        using view = refql::detail::document<value::binary, std::string_view>;
        auto read = [&]() -> result<view> {
            return row.value(index, static_cast<unsigned>(codec<value>::type))
                .and_then(codec<value>::view).transform([](auto text) { return view(text); });
        };
        if constexpr (refql::detail::is_optional<T>) {
            return row.is_null(index).and_then([&](bool empty) -> result<std::optional<view>> {
                if (empty) return std::nullopt;
                return read().transform([](auto v) { return std::optional{v}; });
            });
        } else return read();
    } else {
        static_assert(std::same_as<value, std::string> || std::same_as<value, std::vector<std::byte>>);
        constexpr auto type = std::to_underlying(codec<value>::type);
        auto borrow = [](std::string_view bytes) {
            if constexpr (std::same_as<value, std::string>)
                return bytes;
            else
                return std::as_bytes(std::span(bytes));
        };
        if constexpr (refql::detail::is_optional<T>)
            return row.nullable_value(index, type).transform([&](auto bytes) { return bytes.transform(borrow); });
        else
            return row.value(index, type).transform(borrow);
    }
}

} // namespace refql::postgres

#endif // REFQL_POSTGRES_MAPPING_H
