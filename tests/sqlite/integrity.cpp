#include "check.hpp"

#include <algorithm>

using namespace refql::sqlite;
using test::require;

int main()
{
    auto db = require(connection::open(":memory:"));
    CHECK(require(check_foreign_keys(db)).valid());
    require(db.execute("CREATE TABLE parent(id INTEGER PRIMARY KEY)"));
    require(db.execute(R"(CREATE TABLE "child""s"(
        ref INTEGER REFERENCES parent(id) DEFERRABLE INITIALLY DEFERRED))"));
    require(db.execute("CREATE TABLE other(id INT PRIMARY KEY, ref INTEGER REFERENCES parent(id)) WITHOUT ROWID"));
    require(db.execute("CREATE TEMP TABLE parent(id INTEGER PRIMARY KEY)"));
    require(db.execute("CREATE TEMP TABLE ignored(ref INTEGER REFERENCES parent(id))"));

    // An explicit check can see a deferred violation before commit.
    {
        auto tx = require(db.begin_transaction(transaction_mode::immediate));
        require(db.execute(R"(INSERT INTO "child""s" VALUES(99))"));
        auto pending = require(check_foreign_keys(db));
        CHECK(!pending.valid() && pending.violations.size() == 1 && tx.active());
        require(tx.rollback());
    }
    CHECK(require(check_foreign_keys(db)).valid());

    require(db.execute("PRAGMA foreign_keys = OFF"));
    require(db.execute("INSERT INTO temp.ignored VALUES(55)"));
    require(db.execute(R"(INSERT INTO "child""s"(rowid,ref) VALUES(5000000000,99),(2,NULL))"));
    require(db.execute("INSERT INTO other VALUES(1,88)"));
    require(db.execute("PRAGMA query_only = ON"));
    auto report = require(check_foreign_keys(db));
    CHECK(!report.valid() && report.violations.size() == 2);
    CHECK(sqlite3_get_autocommit(db.handle()) && sqlite3_next_stmt(db.handle(), nullptr) == nullptr);
    require(db.execute("PRAGMA query_only = OFF"));
    require(db.execute("INSERT INTO other VALUES(2,88)")); // Enforcement still disabled.
    require(db.execute("PRAGMA foreign_keys = ON"));
    CHECK(require(check_foreign_keys(db)).violations.size() == 3);
    require(db.execute("INSERT INTO main.parent VALUES(88),(99)"));
    CHECK(require(check_foreign_keys(db)).valid()); // Excludes temp.ignored.

    require(db.execute("CREATE TABLE broken(ref INTEGER REFERENCES parent(missing))"));
    auto malformed = check_foreign_keys(db);
    CHECK(!malformed && malformed.error().code == SQLITE_ERROR);
    require(db.close());
    CHECK(!check_foreign_keys(db));

    auto& violations = report.violations;
    std::ranges::sort(violations, {}, &foreign_key_violation::child_table);
    CHECK(violations[0].child_table == "child\"s" && violations[0].rowid == 5'000'000'000);
    CHECK(violations[1].child_table == "other" && !violations[1].rowid);
    for (const auto& issue : violations)
        CHECK(issue.parent_table == "parent" && issue.foreign_key_id == 0);
}
