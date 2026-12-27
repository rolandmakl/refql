#include "catalog.hpp"

#include <iostream>

refql::result<void> run(refql::sqlite::connection& db)
{
    // Populate a version 1 database entirely in memory.
    auto setup = db.execute("CREATE TABLE books(id INT NOT NULL PRIMARY KEY, title TEXT NOT NULL)")
        .and_then([&] { return db.execute("INSERT INTO books VALUES(1, 'The Odyssey')"); })
        .and_then([&] { return db.execute("PRAGMA main.user_version = 1"); });
    if (!setup)
        return setup;

    if (auto upgrade = catalog::upgrade_v1_to_v2(db); !upgrade)
        return upgrade;
    if (auto rebuild = catalog::rebuild_title_cache(db); !rebuild)
        return rebuild;

    auto report = refql::validate_schema<catalog::book, catalog::title_cache>(db);
    if (!report)
        return refql::unexpected(report.error());
    for (const auto& table : report->tables)
        for (const auto& issue : table.issues)
            std::cerr << table.table << '.' << issue.column << " expected " << issue.expected
                      << ", found " << issue.actual << '\n';
    if (!report->valid())
        return refql::unexpected(refql::error{-1, -1, "schema drift", "inspect"});
    std::cout << "Catalog upgraded and title cache rebuilt. Both tables validated.\n";
    return {};
}

int main()
{
    auto db = refql::sqlite::connection::open(":memory:");
    auto status = db.and_then(run);
    if (!status) {
        std::cerr << status.error().operation << " failed with " << status.error().message << '\n';
        return 1;
    }
}
