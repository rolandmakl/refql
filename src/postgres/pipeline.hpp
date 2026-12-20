#pragma once

#include <refql/postgres/operations.hpp>

namespace refql::postgres::detail {

class pipeline
{
public:
    using request = ordered_insert_request<parameter_list, row_view>;
    static result<void> run(prepared_statement&, request, std::size_t window);
};

} // namespace refql::postgres::detail
