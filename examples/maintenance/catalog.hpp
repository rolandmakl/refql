#ifndef REFQL_EXAMPLE_MAINTENANCE_CATALOG_H
#define REFQL_EXAMPLE_MAINTENANCE_CATALOG_H

#include <refql/sqlite.hpp>

// Application code. This catalog owns main.user_version and its disposable cache.
namespace catalog {

using refql::result;
using refql::sqlite::connection;
using refql::sqlite::transaction_mode;

struct [[=refql::table{"books"}]] book
{
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"title"}]] std::string display_title;
    std::optional<int> year;
};

struct title_cache
{
    [[=refql::primary_key{}]] int id;
    std::string title;
};

inline result<std::int64_t> version(connection& db)
{
    auto stmt = db.prepare("PRAGMA main.user_version");
    if (!stmt)
        return std::unexpected(stmt.error());
    auto row = stmt->step();
    if (!row)
        return std::unexpected(row.error());
    if (!*row)
        return std::unexpected(refql::error{-1, -1, "missing catalog version", "version"});
    return (**row).integer(0);
}

inline result<void> upgrade_v1_to_v2(connection& db)
{
    auto tx = db.begin_transaction(transaction_mode::immediate);
    if (!tx)
        return std::unexpected(tx.error());
    auto current = version(db);
    if (!current)
        return std::unexpected(current.error());
    if (*current != 1)
        return std::unexpected(refql::error{-1, -1, "expected catalog version 1", "upgrade"});

    auto altered = db.execute("ALTER TABLE main.books ADD COLUMN year INTEGER");
    if (!altered)
        return altered;

    auto schema = refql::validate_table<book>(db);
    if (!schema)
        return std::unexpected(schema.error());
    if (!schema->valid())
        return std::unexpected(refql::error{-1, -1, "unexpected books schema", "upgrade"});

    auto integrity = refql::sqlite::check_foreign_keys(db);
    if (!integrity)
        return std::unexpected(integrity.error());
    if (!integrity->valid())
        return std::unexpected(refql::error{-1, -1, "orphaned catalog records", "upgrade"});

    return db.execute("PRAGMA main.user_version = 2")
        .and_then([&] { return tx->commit(); });
}

// Only this derived table is disposable. Rebuild it on explicit request.
inline result<void> rebuild_title_cache(connection& db)
{
    auto tx = db.begin_transaction(transaction_mode::immediate);
    if (!tx)
        return std::unexpected(tx.error());
    return db.execute("DROP TABLE IF EXISTS main.title_cache")
        .and_then([&] { return refql::create_table<title_cache>(db); })
        .and_then([&] {
            return db.execute("INSERT INTO main.title_cache(id, title) SELECT id, title FROM main.books");
        })
        .and_then([&] { return tx->commit(); });
}

} // namespace catalog

#endif // REFQL_EXAMPLE_MAINTENANCE_CATALOG_H
