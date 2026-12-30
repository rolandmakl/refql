#ifndef REFQL_POSTGRES_DETAIL_PIPELINE_H
#define REFQL_POSTGRES_DETAIL_PIPELINE_H

#include <refql/postgres/operations.hpp>

namespace refql::postgres::detail {

class pipeline
{
public:
    static result<result_buffer> execute_once(prepared_statement&, operation_callback<parameter_list>);
    using request = ordered_insert_request<parameter_list, row_view>;
    static result<void> run(prepared_statement&, request, std::size_t window);
};

} // namespace refql::postgres::detail

#endif // REFQL_POSTGRES_DETAIL_PIPELINE_H
