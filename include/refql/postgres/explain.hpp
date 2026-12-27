#ifndef REFQL_POSTGRES_EXPLAIN_H
#define REFQL_POSTGRES_EXPLAIN_H

#include <refql/postgres/connection.hpp>

namespace refql::postgres {

enum class explain_format { text, json };

struct explain_options
{
    bool buffers = false;
    explain_format format = explain_format::text;
};

[[nodiscard]] result<std::string> explain(connection&, std::string_view sql, explain_options = {},
                                          const parameter_list& = {});
/// Executes the command, including any side effects.
[[nodiscard]] result<std::string> explain_analyze(connection&, std::string_view sql, explain_options = {},
                                                  const parameter_list& = {});

} // namespace refql::postgres

#endif // REFQL_POSTGRES_EXPLAIN_H
