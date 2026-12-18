#include "../../examples/maintenance/catalog.hpp"
#include "../sqlite/check.hpp"

#include <filesystem>

using refql::sqlite::connection;
using test::require;

int main()
{
    auto dir = (std::filesystem::temp_directory_path() / "refql-catalog-XXXXXX").string();
    CHECK(mkdtemp(dir.data()) != nullptr);
    auto path = dir + "/catalog.db";
    {
        auto db = require(connection::open(path));
        require(db.execute("CREATE TABLE books(id INT NOT NULL PRIMARY KEY, title TEXT NOT NULL)"));
        require(db.execute("INSERT INTO books VALUES(1, 'A title')"));
        require(db.execute("CREATE TABLE reviews(book_id INTEGER REFERENCES books(id))"));
        require(db.execute("PRAGMA foreign_keys = OFF"));
        require(db.execute("INSERT INTO reviews VALUES(2)"));
        require(db.execute("PRAGMA foreign_keys = ON"));
        require(db.execute("PRAGMA main.user_version = 1"));
        auto failed = catalog::upgrade_v1_to_v2(db);
        CHECK(!failed && failed.error().message == "orphaned catalog records");
        CHECK(sqlite3_get_autocommit(db.handle()));
    }
    {
        auto db = require(connection::open(path));
        CHECK(require(catalog::version(db)) == 1);
        CHECK(!db.prepare("SELECT year FROM books"));
        require(db.execute("UPDATE reviews SET book_id = 1"));
        require(catalog::upgrade_v1_to_v2(db));
        CHECK(!catalog::upgrade_v1_to_v2(db)); // No replay on a newer version.
        require(db.execute("CREATE TABLE title_cache(obsolete TEXT)"));
        require(db.execute("INSERT INTO title_cache VALUES('stale')"));
        require(catalog::rebuild_title_cache(db));
    }
    {
        auto db = require(connection::open(path));
        CHECK(require(catalog::version(db)) == 2);
        CHECK(require(refql::validate_schema<catalog::book, catalog::title_cache>(db)).valid());
        auto stmt = require(db.prepare("SELECT b.title, b.year, c.title FROM books b "
                                       "JOIN title_cache c ON c.id = b.id WHERE b.id = 1"));
        auto row = test::next(stmt);
        CHECK(require(row.text(0)) == "A title" && require(row.is_null(1)));
        CHECK(require(row.text(2)) == "A title" && !require(stmt.step()));
    }
    std::filesystem::remove_all(dir);

    // Rebuilding from a missing source must roll back the cache drop.
    auto db = require(connection::open(":memory:"));
    require(db.execute("CREATE TABLE title_cache(old_value TEXT)"));
    require(db.execute("INSERT INTO title_cache VALUES('previous')"));
    CHECK(!catalog::rebuild_title_cache(db));
    auto previous = require(db.prepare("SELECT old_value FROM title_cache"));
    CHECK(require(test::next(previous).text(0)) == "previous");
}
