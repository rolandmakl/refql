#include <refql/sqlite/integrity.hpp>
#include <refql/sqlite/codec.hpp>

#include "state.hpp"

namespace refql::sqlite {

result<foreign_key_report> check_foreign_keys(connection& db)
{
    auto stmt = db.prepare("PRAGMA main.foreign_key_check");
    if (!stmt)
        return refql::unexpected(std::move(stmt.error()));
    // A silently ignored pragma must never pass as a clean scan.
    if (sqlite3_column_count(stmt->handle()) != 4)
        return detail::failure(SQLITE_ERROR, "foreign_key_check", "unexpected result columns");

    foreign_key_report report;
    for (;;) {
        auto row = stmt->step();
        if (!row)
            return refql::unexpected(std::move(row.error()));
        if (!*row)
            return report;

        auto child = read_value<std::string>(**row, 0);
        if (!child)
            return refql::unexpected(std::move(child.error()));
        auto rowid = read_value<std::optional<std::int64_t>>(**row, 1);
        if (!rowid)
            return refql::unexpected(std::move(rowid.error()));
        auto parent = read_value<std::string>(**row, 2);
        if (!parent)
            return refql::unexpected(std::move(parent.error()));
        auto id = read_value<std::int64_t>(**row, 3);
        if (!id)
            return refql::unexpected(std::move(id.error()));
        report.violations.push_back({std::move(*child), *rowid, std::move(*parent), *id});
    }
}

} // namespace refql::sqlite
