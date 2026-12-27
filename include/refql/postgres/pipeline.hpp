#ifndef REFQL_POSTGRES_PIPELINE_H
#define REFQL_POSTGRES_PIPELINE_H

#include <refql/postgres/connection.hpp>
#include <refql/postgres/policy.hpp>
#include <span>

namespace refql::postgres {

struct pipeline_command
{
    std::string sql;
    parameter_list params{};
};

/// Execute one parameterized statement per command, in order, within an
/// explicit transaction. On failure discard results and stop at the failed window.
[[nodiscard]] result<std::vector<result_buffer>> execute_pipeline(
    connection&, std::span<const pipeline_command>, pipelined = {});

} // namespace refql::postgres

#endif // REFQL_POSTGRES_PIPELINE_H
