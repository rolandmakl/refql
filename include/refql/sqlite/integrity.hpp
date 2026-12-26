#ifndef REFQL_SQLITE_INTEGRITY_H
#define REFQL_SQLITE_INTEGRITY_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <refql/sqlite/connection.hpp>

namespace refql::sqlite {

struct foreign_key_violation
{
    std::string child_table;
    std::optional<std::int64_t> rowid; // Empty for WITHOUT ROWID tables.
    std::string parent_table;
    std::int64_t foreign_key_id; // The id in the child's foreign_key_list.
};

struct foreign_key_report
{
    std::vector<foreign_key_violation> violations;

    [[nodiscard]] bool valid() const noexcept { return violations.empty(); }
};

// Read all violations in main, including uncommitted changes visible to db.
[[nodiscard]] result<foreign_key_report> check_foreign_keys(connection& db);

} // namespace refql::sqlite

#endif // REFQL_SQLITE_INTEGRITY_H
