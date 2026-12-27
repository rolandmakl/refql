#ifndef REFQL_POSTGRES_COPY_H
#define REFQL_POSTGRES_COPY_H

#include <functional>
#include <refql/postgres/objects.hpp>

namespace refql::postgres {

enum class copy_format { text, csv, binary };

struct copy_options
{
    copy_format format = copy_format::text;
    bool header = false;
    std::vector<std::string> columns{};
};

/// Return nullopt at EOF. Chunks may split rows and contain embedded zeroes.
using copy_source = std::function<result<std::optional<std::string>>()>;
/// The chunk is borrowed only until the callback returns.
using copy_sink = std::function<result<void>(std::string_view)>;

[[nodiscard]] result<std::int64_t> copy_from(connection&, const object_name&, const copy_source&, copy_options = {});
[[nodiscard]] result<std::int64_t> copy_to(connection&, const object_name&, const copy_sink&, copy_options = {});

} // namespace refql::postgres

#endif // REFQL_POSTGRES_COPY_H
