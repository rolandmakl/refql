#pragma once

#include <concepts>
#include <memory>
#include <type_traits>

#include <refql/error.hpp>
#include <refql/metadata.hpp>
#include <refql/query/description.hpp>

namespace refql {

// C++23, non-owning and synchronous. Only named callbacks can be borrowed.
// The constructor pairs each object with its own typed invocation function.
template<class Argument>
class operation_callback
{
public:
    template<class F>
        requires (!std::same_as<std::remove_cvref_t<F>, operation_callback>)
              && std::is_invocable_r_v<result<void>, const F&, Argument&>
    operation_callback(F& function) noexcept
        : object_(std::addressof(function)),
          invoke_([](const void* object, Argument& arg) {
              return (*static_cast<const F*>(object))(arg);
          })
    { }

    [[nodiscard]] result<void> operator()(Argument& arg) const
    {
        return invoke_(object_, arg);
    }

private:
    const void* object_;
    result<void> (*invoke_)(const void*, Argument&);
};

template<class Writer, class Reader>
struct insert_request
{
    table_metadata table;
    operation_callback<Writer> write;
    operation_callback<const Reader> read_key;
};

template<class Writer, class Reader>
struct find_request
{
    table_metadata table;
    operation_callback<Writer> write_key;
    operation_callback<const Reader> read;
};

template<class Reader>
struct list_request
{
    table_metadata table;
    operation_callback<const Reader> read;
};

template<class Writer>
struct update_request
{
    table_metadata table;
    operation_callback<Writer> write;
};

template<class Writer>
struct erase_request
{
    table_metadata table;
    operation_callback<Writer> write_key;
};

// Only the returned cursor may survive open_select. Bind during this call.
template<class Writer>
struct open_select_request
{
    table_metadata table;
    select_description query;
    operation_callback<Writer> write;
};

template<class Writer, class Reader>
struct select_request
{
    table_metadata table;
    select_description query;
    operation_callback<Writer> write;
    operation_callback<const Reader> read;
};

} // namespace refql
