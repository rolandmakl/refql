#include <refql/postgres/explain.hpp>
#include "state.hpp"

namespace refql::postgres {
namespace {

result<std::string> render_plan(connection& db, std::string_view sql, explain_options options,
                                const parameter_list& params, bool analyze)
{
    if (sql.empty() || (options.buffers && !analyze))
        return detail::failure("explain", "expected SQL and ANALYZE for buffer statistics");
    std::string command = "EXPLAIN (";
    if (analyze)
        command += "ANALYZE, ";
    if (options.buffers)
        command += "BUFFERS, ";
    unsigned type;
    switch (options.format) {
    case explain_format::text: command += "FORMAT TEXT) "; type = 25; break;
    case explain_format::json: command += "FORMAT JSON) "; type = 114; break;
    default: return detail::failure("explain", "invalid plan format");
    }
    command.append(sql);
    auto rows = db.execute(command, params);
    if (!rows)
        return refql::unexpected(rows.error());
    if (rows->row_count() == 0 || rows->column_count() != 1)
        return detail::failure("explain", "missing plan");
    std::string output;
    for (int i = 0; i < rows->row_count(); ++i) {
        auto line = rows->row(i)->value(0, type);
        if (!line)
            return refql::unexpected(line.error());
        if (i)
            output += '\n';
        output += *line;
    }
    return output;
}

} // namespace

result<std::string> explain(connection& db, std::string_view sql, explain_options options,
                            const parameter_list& params)
{
    return render_plan(db, sql, options, params, false);
}

result<std::string> explain_analyze(connection& db, std::string_view sql, explain_options options,
                                    const parameter_list& params)
{
    return render_plan(db, sql, options, params, true);
}

} // namespace refql::postgres
