#ifndef REFQL_SQLITE_MAINTENANCE_H
#define REFQL_SQLITE_MAINTENANCE_H

#include <refql/sqlite/connection.hpp>

namespace refql::sqlite {

struct integrity_report
{
    std::vector<std::string> issues;
    [[nodiscard]] bool valid() const noexcept { return issues.empty(); }
};

[[nodiscard]] result<integrity_report> quick_check(connection&);
[[nodiscard]] result<integrity_report> integrity_check(connection&);
[[nodiscard]] result<void> optimize(connection&);
[[nodiscard]] result<void> analyze(connection&);
[[nodiscard]] result<void> vacuum(connection&);
[[nodiscard]] result<void> vacuum_into(connection&, std::string_view path);

struct database_info
{
    std::string name;
    std::string filename;
};

[[nodiscard]] result<void> attach(connection&, std::string_view path, std::string_view name);
[[nodiscard]] result<void> detach(connection&, std::string_view name);
[[nodiscard]] result<std::vector<database_info>> list_databases(connection&);

struct plan_step
{
    std::int64_t id;
    std::int64_t parent;
    std::string detail;
};

using query_plan = std::vector<plan_step>;
[[nodiscard]] result<query_plan> explain_query_plan(connection&, std::string_view sql);

namespace detail {
result<query_plan> read_plan(statement&);
}

} // namespace refql::sqlite

#endif // REFQL_SQLITE_MAINTENANCE_H
