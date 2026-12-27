#include <refql/sqlite/maintenance.hpp>
#include "session.hpp"

namespace refql::sqlite {

namespace {

result<integrity_report> inspect(connection& db, const char* sql)
{
    auto stmt = db.prepare(sql);
    if (!stmt)
        return refql::unexpected(stmt.error());
    integrity_report report;
    auto status = detail::rows(*stmt, [&](const row_view& row) -> result<void> {
        auto text = row.text(0);
        if (!text)
            return refql::unexpected(text.error());
        report.issues.emplace_back(*text);
        return {};
    });
    if (!status)
        return refql::unexpected(status.error());
    if (report.issues.empty())
        return detail::failure(SQLITE_ERROR, "integrity_check", "missing integrity report");
    if (report.issues.size() == 1 && report.issues[0] == "ok")
        report.issues.clear();
    return report;
}

result<void> command(connection& db, const char* sql, std::string_view name)
{
    if (!detail::valid_name(name))
        return detail::failure(SQLITE_MISUSE, sql, "empty name or embedded NUL");
    auto stmt = db.prepare(sql);
    if (!stmt)
        return refql::unexpected(stmt.error());
    if (auto bound = stmt->bind(1, name); !bound)
        return bound;
    return stmt->execute();
}

} // namespace

result<integrity_report> quick_check(connection& db) { return inspect(db, "PRAGMA main.quick_check"); }
result<integrity_report> integrity_check(connection& db) { return inspect(db, "PRAGMA main.integrity_check"); }
result<void> analyze(connection& db) { return db.execute("ANALYZE main"); }
result<void> vacuum(connection& db) { return db.execute("VACUUM main"); }

result<void> optimize(connection& db)
{
    auto stmt = db.prepare("PRAGMA main.optimize");
    if (!stmt)
        return refql::unexpected(stmt.error());
    return detail::rows(*stmt, [](const row_view&) { return result<void>{}; });
}

result<void> vacuum_into(connection& db, std::string_view path)
{
    return command(db, "VACUUM main INTO ?", path);
}

result<void> attach(connection& db, std::string_view path, std::string_view name)
{
    if (!detail::valid_name(name) || !detail::valid_name(path))
        return detail::failure(SQLITE_MISUSE, "attach", "invalid path or name");
    auto stmt = db.prepare("ATTACH DATABASE ? AS ?");
    if (!stmt)
        return refql::unexpected(stmt.error());
    if (auto bound = stmt->bind(1, path); !bound)
        return bound;
    if (auto bound = stmt->bind(2, name); !bound)
        return bound;
    return stmt->execute();
}

result<void> detach(connection& db, std::string_view name)
{
    return command(db, "DETACH DATABASE ?", name);
}

result<std::vector<database_info>> list_databases(connection& db)
{
    auto stmt = db.prepare("PRAGMA database_list");
    if (!stmt)
        return refql::unexpected(stmt.error());
    std::vector<database_info> entries;
    auto status = detail::rows(*stmt, [&](const row_view& row) -> result<void> {
        auto name = row.text(1);
        auto file = row.text(2);
        if (!name || !file)
            return detail::failure(SQLITE_MISMATCH, "database_list", "invalid database entry");
        entries.push_back({std::string(*name), std::string(*file)});
        return {};
    });
    if (!status)
        return refql::unexpected(status.error());
    return entries;
}

result<statement_statistics> statement::statistics(bool reset) const
{
    auto stmt = handle();
    if (!stmt)
        return detail::failure(SQLITE_MISUSE, "statistics", "statement finalized");
    auto count = [=](int key) { return sqlite3_stmt_status(stmt, key, reset); };
    return statement_statistics{count(SQLITE_STMTSTATUS_FULLSCAN_STEP), count(SQLITE_STMTSTATUS_SORT),
        count(SQLITE_STMTSTATUS_AUTOINDEX), count(SQLITE_STMTSTATUS_VM_STEP), count(SQLITE_STMTSTATUS_REPREPARE),
        count(SQLITE_STMTSTATUS_RUN), count(SQLITE_STMTSTATUS_MEMUSED)};
}

result<query_plan> detail::read_plan(statement& stmt)
{
    query_plan plan;
    auto status = rows(stmt, [&](const row_view& row) -> result<void> {
        auto id = row.integer(0);
        auto parent = row.integer(1);
        auto text = row.text(3);
        if (!id || !parent || !text)
            return failure(SQLITE_MISMATCH, "explain", "invalid query plan row");
        plan.push_back({*id, *parent, std::string(*text)});
        return {};
    });
    if (!status)
        return refql::unexpected(status.error());
    return plan;
}

result<query_plan> explain_query_plan(connection& db, std::string_view sql)
{
    auto stmt = db.prepare("EXPLAIN QUERY PLAN " + std::string(sql));
    if (!stmt)
        return refql::unexpected(stmt.error());
    return detail::read_plan(*stmt);
}

} // namespace refql::sqlite
