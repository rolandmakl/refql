#include "check.hpp"

using namespace refql::sqlite;
using test::require;

int main()
{
    auto db = require(connection::open(":memory:"));
    require(db.execute("CREATE TABLE t(id INTEGER PRIMARY KEY)"));
    int changed = 0, rolled_back = 0, traced = 0;
    {
        auto updates = require(update_hook(db, [&](change_event e) {
            CHECK(e.table == "t" && e.database == "main" && e.rowid == 1);
            CHECK(e.kind == change_kind::insert);
            ++changed;
        }));
        CHECK(!update_hook(db, [](change_event) {}));
        auto trace_guard = require(trace(db, [&](std::string_view sql) { traced += sql.starts_with("INSERT"); }));
        auto moved = std::move(updates);
        CHECK(!db.close());
        auto rollback = require(rollback_hook(db, [&] { ++rolled_back; }));
        auto veto = require(commit_hook(db, [] { return false; }));
        CHECK(!db.execute("INSERT INTO t VALUES (1)"));
        CHECK(changed == 1 && traced == 1 && rolled_back == 1 && !veto.failed());
    }
    require(db.execute("INSERT INTO t VALUES (1)"));
    CHECK(changed == 1 && traced == 1);
    {
        auto throws = require(update_hook(db, [](change_event) { throw 1; }));
        require(db.execute("DELETE FROM t WHERE id = 1"));
        CHECK(throws.failed());
    }
    CHECK(!progress_handler(db, 0, [] { return true; }));
    {
        std::stop_source stop;
        auto cancel = require(progress_handler(db, stop.get_token(), 1));
        auto stmt = require(db.prepare("SELECT 42"));
        stop.request_stop();
        auto interrupted = stmt.step();
        CHECK(!interrupted && interrupted.error().code == SQLITE_INTERRUPT);
    }
    {
        auto guard = require(progress_handler(db, 1, []() -> bool { throw 1; }));
        CHECK(!db.execute("INSERT INTO t VALUES (3)") && guard.failed());
    }
    require(db.execute("INSERT INTO t VALUES (3)"));
    require(db.close());
}
