#include "check.hpp"
#include "../shared/temporary_directory.hpp"

#include <future>

using namespace refql::sqlite;
using namespace std::chrono_literals;
using refql::session_status;
using test::require;

static_assert(std::copyable<connection_factory> && refql::connection_factory<connection_factory>);
static_assert(std::same_as<refql::factory_connection_t<connection_factory>, connection>);
static_assert(refql::connection_factory<decltype([] { return connection::open(":memory:"); })>);

void local_state(connection& db)
{
    CHECK(refql::pool_reusable(db));
    {
        auto stmt = require(db.prepare("SELECT 1"));
        CHECK(inspect_session(db) == session_status::outstanding_resource && !pool_reusable(db));
    }
    sqlite3_stmt* raw{};
    CHECK(sqlite3_prepare_v2(db.handle(), "SELECT 2", -1, &raw, nullptr) == SQLITE_OK);
    CHECK(!pool_reusable(db));
    CHECK(sqlite3_finalize(raw) == SQLITE_OK);
    {
        auto hook = require(rollback_hook(db, [] {}));
        CHECK(inspect_session(db) == session_status::callback_registered);
    }
    require(db.execute("BEGIN"));
    CHECK(inspect_session(db) == session_status::in_transaction);
    require(db.execute("ROLLBACK"));
    {
        auto dest = require(connection::open(":memory:"));
        auto copy = require(backup::start(db, dest));
        CHECK(inspect_session(dest) == session_status::busy && !dest.factory());
        CHECK(!pool_reusable(db));
    }
    CHECK(pool_reusable(db));
    require(create_function(db, "echo", [](function_args args) -> refql::result<sql_value> {
        return args.front();
    }, {.arity = 1}));
    CHECK(inspect_session(db) == session_status::callback_registered);
    auto fresh = require(db.reopen());
    CHECK(pool_reusable(fresh) && !fresh.prepare("SELECT echo(1)"));
}

int main()
{
    test::temporary_directory dir;
    auto path = dir.file("factory.db");
    connection_factory create{std::string(path), {.busy_timeout = 37ms}};
    CHECK(!connection::open(path, {.access = access_mode::read_only}));
    auto copy = create;
    auto moved = std::move(copy);
    CHECK(!copy());
    auto db = require(moved());
    require(db.execute("CREATE TABLE t(id INTEGER)"));
    require(set_busy_timeout(db, 3ms));
    {
        auto tx = require(db.begin_transaction());
        CHECK(inspect_session(db) == session_status::in_transaction);
        auto other = require(db.reopen());
        CHECK(other.handle() != db.handle() && require(other.autocommit()));
        CHECK(require(get_busy_timeout(other)) == 37ms && require(get_busy_timeout(db)) == 3ms);
        require(other.prepare("SELECT * FROM t"));
        CHECK(tx.active());
    }
    local_state(db);
    auto from_db = require(db.factory());
    auto owner = std::move(db);
    CHECK(!db.factory() && !db.reopen() && inspect_session(db) == session_status::closed);
    require(owner.close());
    CHECK(!owner.factory() && !owner.reopen() && !pool_reusable(owner));
    auto reopened = require(from_db.open());
    CHECK(require(get_busy_timeout(reopened)) == 37ms);

    auto legacy = require(connection::open(path));
    CHECK(require(legacy.reopen()).handle() != legacy.handle());
    auto readonly = require(connection::open("file:" + path + "?mode=ro", {
        .access = access_mode::read_only, .uri = true}));
    auto again = require(readonly.reopen());
    CHECK(require(again.read_only()) && !again.execute("INSERT INTO t VALUES (1)"));
    CHECK(!connection_factory(path, {.busy_timeout = -1ms})());
    for (auto name : {":memory:", "", "file:mem?mode=memory&cache=private"}) {
        connection_factory temporary{name, {.uri = true}};
        auto memory = require(temporary());
        CHECK(!memory.factory() && !memory.reopen());
        require(memory.execute("CREATE TABLE private_data(id INTEGER)"));
        CHECK(!require(temporary()).prepare("SELECT * FROM private_data"));
    }
    if (require(features(legacy)).serialization) {
        auto image = require(serialize(legacy));
        auto memory = require(deserialize(image));
        CHECK(!memory.factory() && !memory.reopen());
    }
    if (threadsafe()) {
        auto open = [&] { return require(require(create()).filename()); };
        auto worker = std::async(std::launch::async, open);
        auto filename = open();
        CHECK(filename == worker.get());
    }
}
