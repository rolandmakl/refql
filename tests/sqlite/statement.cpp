#include "check.hpp"

#include <refql/sqlite/operations.hpp>

#include <limits>
#include <type_traits>

using namespace refql::sqlite;
using test::require;
using test::next;

static_assert(!std::is_copy_constructible_v<statement>);
static_assert(!std::is_copy_assignable_v<statement>);
static_assert(std::is_nothrow_move_constructible_v<statement>);
static_assert(std::is_nothrow_move_assignable_v<statement>);

void eager_rows(connection& db)
{
    auto query = require(db.prepare("SELECT 1 UNION ALL SELECT abs(?) UNION ALL SELECT 3"));
    std::int64_t parameter = -2;
    auto write = [&](statement& stmt) { return stmt.bind(1, parameter); };
    std::optional<row_view> previous;
    int count = 0;
    bool stop = false;
    auto read = [&](const row_view& row) -> refql::result<void> {
        if (previous)
            CHECK(!previous->integer(0));
        previous = row;
        CHECK(require(row.integer(0)) == ++count);
        if (stop)
            return codec_error("stop reading");
        return {};
    };
    auto run = [&] {
        count = 0;
        auto result = execute_select(query, {{}, write, read});
        CHECK(previous && !previous->integer(0));
        return result;
    };

    require(run());
    CHECK(count == 3);
    stop = true;
    auto stopped = run();
    CHECK(!stopped && count == 1 && stopped.error().message == "stop reading");
    stop = false;
    parameter = std::numeric_limits<std::int64_t>::min(); // abs overflows on the second step.
    auto failed = run();
    CHECK(!failed && count == 1 && failed.error().operation == "step");
    CHECK(failed.error().code == SQLITE_ERROR);
    parameter = 2;
    require(run());
    CHECK(count == 3);
}

int main()
{
    auto db = require(connection::open(":memory:"));
    eager_rows(db);
    require(db.execute("CREATE TABLE items(id INTEGER PRIMARY KEY, label TEXT)"));
    auto insert = require(db.prepare("INSERT INTO items VALUES (?, ?)"));
    require(insert.bind(1, 1));
    require(insert.bind(2, "one"));
    require(insert.execute());
    CHECK(!insert.execute()); // No implicit re-execution after DONE.
    CHECK(!insert.bind(1, 2));
    require(insert.reset());
    require(insert.bind(1, 2));
    require(insert.execute()); // Second parameter retained.
    require(insert.reset());
    require(insert.clear_bindings());
    require(insert.bind(1, 3));
    require(insert.execute()); // Second parameter is now NULL.

    require(insert.reset());
    auto duplicate = insert.execute();
    CHECK(!duplicate && duplicate.error().code == SQLITE_CONSTRAINT);
    CHECK(duplicate.error().extended_code == SQLITE_CONSTRAINT_PRIMARYKEY);
    auto previous = insert.reset();
    CHECK(!previous && previous.error().code == SQLITE_CONSTRAINT);
    require(insert.bind(1, 4));
    require(insert.execute());
    require(insert.reset());
    CHECK(!insert.execute());
    auto final = insert.finalize();
    CHECK(!final && final.error().code == SQLITE_CONSTRAINT);
    CHECK(!insert.handle());
    require(insert.finalize());
    CHECK(!insert.reset() && !insert.step() && !insert.clear_bindings());

    auto query = require(db.prepare("SELECT id, label FROM items ORDER BY id"));
    CHECK(!query.execute());
    auto first = next(query);
    auto moved = std::move(query);
    CHECK(!query.handle() && !query.step());
    CHECK(require(first.column_count()) == 2);
    CHECK(require(first.column_name(1)) == "label");
    CHECK(require(first.text(1)) == "one");
    CHECK(!first.column_type(-1) && !first.column_name(2));
    CHECK(!moved.clear_bindings());
    auto second = next(moved);
    CHECK(!first.column_count());
    CHECK(require(second.integer(0)) == 2);
    CHECK(require(second.text(1)) == "one");
    CHECK(require(next(moved).is_null(1)));
    auto last = next(moved);
    CHECK(!require(moved.step()));
    CHECK(!last.is_null(1));
    CHECK(!moved.step());

    require(moved.reset());
    auto before_reset = next(moved);
    require(moved.reset());
    auto after_reset = next(moved);
    CHECK(!before_reset.integer(0));
    CHECK(require(after_reset.integer(0)) == 1);
    require(moved.finalize());
    CHECK(!after_reset.integer(0));

    auto expired = [&] {
        auto local = require(db.prepare("SELECT 1"));
        return next(local);
    }();
    CHECK(!expired.integer(0));
    auto replacement = require(db.prepare("SELECT 17"));
    auto old = next(replacement);
    auto source = require(db.prepare("SELECT 23"));
    auto live = next(source);
    replacement = std::move(source);
    CHECK(!old.integer(0) && !source.handle());
    CHECK(require(live.integer(0)) == 23);
    require(replacement.finalize());
    require(db.close()); // Expired views do not retain resources.
}
