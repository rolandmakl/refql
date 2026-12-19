#pragma once

#include <refql/detail/mapping.hpp>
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

} // namespace refql::postgres
