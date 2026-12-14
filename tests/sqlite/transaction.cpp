#include "check.hpp"

#include <type_traits>

using namespace refql::sqlite;
using test::require;

static_assert(!std::is_copy_constructible_v<transaction>);
static_assert(!std::is_copy_assignable_v<transaction>);
static_assert(std::is_nothrow_move_constructible_v<transaction>);
static_assert(!std::is_move_assignable_v<transaction>);

int main()
{
    auto db = require(connection::open(":memory:"));
    require(db.execute("CREATE TABLE t(id INTEGER PRIMARY KEY)"));
    auto count = [&] {
        auto query = require(db.prepare("SELECT count(*) FROM t"));
        return require(test::next(query).integer(0));
    };
    {
        auto tx = require(db.begin_transaction());
        CHECK(tx.active() && !db.close() && !db.begin_transaction());
        require(db.execute("INSERT INTO t VALUES (1)"));
        CHECK(count() == 1);
    }
    CHECK(count() == 0);
    {
        auto tx = require(db.begin_transaction());
        auto moved = std::move(tx);
        CHECK(!tx.active() && !tx.commit() && moved.active());
        require(db.execute("INSERT INTO t VALUES (1)"));
        require(moved.commit());
        CHECK(!moved.active() && !moved.rollback());
    }
    CHECK(count() == 1);
    {
        auto tx = require(db.begin_transaction());
        require(db.execute("DELETE FROM t"));
        require(tx.rollback());
        CHECK(!tx.active() && !tx.commit());
    }
    CHECK(count() == 1);
    {
        auto tx = require(db.begin_transaction());
        require(db.execute("INSERT INTO t VALUES (2)"));
        CHECK(!db.execute("INSERT OR ROLLBACK INTO t VALUES (1)"));
        CHECK(!tx.active() && !tx.commit());
    }
    CHECK(count() == 1);

    require(db.execute("PRAGMA foreign_keys = ON"));
    require(db.execute("CREATE TABLE child(parent REFERENCES t(id) DEFERRABLE INITIALLY DEFERRED)"));
    {
        auto tx = require(db.begin_transaction());
        require(db.execute("INSERT INTO child VALUES (99)"));
        auto failed = tx.commit();
        CHECK(!failed && failed.error().extended_code == SQLITE_CONSTRAINT_FOREIGNKEY);
        CHECK(tx.active());
    }
    CHECK(sqlite3_get_autocommit(db.handle()));
    auto query = require(db.prepare("SELECT count(*) FROM child"));
    CHECK(require(test::next(query).integer(0)) == 0);

    auto retained = [] {
        auto local = require(connection::open(":memory:"));
        return require(local.begin_transaction());
    }();
    CHECK(retained.active());
    require(retained.rollback());
}
