#include "check.hpp"

#include <future>
#include <libpq-fe.h>

using namespace refql::postgres;
using refql::session_status;
using test::require;

static_assert(std::copyable<connection_factory> && refql::connection_factory<connection_factory>);
static_assert(std::same_as<refql::factory_connection_t<connection_factory>, connection>);
static_assert(refql::connection_factory<decltype([] { return connection::open(""); })>);

void local_state(connection& db)
{
    auto buffered = require(db.execute("SELECT 1"));
    CHECK(refql::pool_reusable(db));
    {
        auto prepared = require(db.prepare("SELECT 1"));
        CHECK(inspect_session(db) == session_status::outstanding_resource && !pool_reusable(db));
    }
    {
        auto guard = require(notice_handler(db, [](const auto&) {}));
        CHECK(inspect_session(db) == session_status::callback_registered);
    }
    {
        auto notifications = require(listen(db, "refql_factory"));
        CHECK(inspect_session(db) == session_status::busy);
    }
    CHECK(PQenterPipelineMode(db.handle()));
    CHECK(!pool_reusable(db));
    CHECK(PQexitPipelineMode(db.handle()));
    CHECK(PQsetnonblocking(db.handle(), 1) == 0);
    CHECK(!pool_reusable(db));
    CHECK(PQsetnonblocking(db.handle(), 0) == 0);
    {
        auto tx = require(db.begin_transaction());
        CHECK(inspect_session(db) == session_status::in_transaction);
        CHECK(!db.execute("SELECT 1/0"));
        CHECK(inspect_session(db) == session_status::failed_transaction);
        auto other = require(db.reopen());
        CHECK(pool_reusable(other) && require(other.backend_pid()) != require(db.backend_pid()));
        CHECK(require(db.transaction_status()) == transaction_state::failed);
        require(tx.rollback());
    }
    CHECK(pool_reusable(db) && buffered.row_count() == 1);
}

int main()
{
    auto plain = test::open();
    CHECK(!plain.factory() && !plain.reopen() && pool_reusable(plain));
    open_options options{
        .host = require(plain.host()),
        .port = std::stoi(require(plain.port())),
        .database = require(plain.database()),
        .user = require(plain.user()),
        .application_name = "refql factory",
        .password = PQpass(plain.handle()),
        .schema = "custom schema"
    };
    CHECK(!require(connection::open(options)).factory());
    connection_factory configured{options};
    options.port = -1;
    CHECK(!connection_factory(options)());
    options.application_name.clear();
    auto db = require(configured.open());
    CHECK(require(get_application_name(db)) == "refql factory");
    require(set_application_name(db, "changed"));
    auto other = require(db.reopen());
    CHECK(require(get_application_name(other)) == "refql factory");
    CHECK(other.schema() == "custom schema" && require(get_application_name(db)) == "changed");
    local_state(other);

    connection_factory raw{std::string(std::getenv("REFQL_TEST_POSTGRES")), std::string("raw schema")};
    auto copy = raw;
    auto moved = std::move(copy);
    CHECK(!copy.open());
    auto first = require(moved());
    auto extracted = require(first.factory());
    auto owner = std::move(first);
    CHECK(!first.reopen() && !first.factory() && inspect_session(first) == session_status::closed);
    require(owner.close());
    CHECK(!owner.reopen() && !owner.factory() && !pool_reusable(owner));
    auto next = require(extracted());
    CHECK(next.schema() == "raw schema" && require(next.database()) == require(plain.database()));

    CHECK(!next.execute("SELECT pg_terminate_backend(pg_backend_pid())"));
    CHECK(inspect_session(next) == session_status::broken && !pool_reusable(next));
    auto replacement = require(next.reopen());
    CHECK(pool_reusable(replacement) && !pool_reusable(next));

    auto open = [&] { return require(require(raw()).database()); };
    auto worker = std::async(std::launch::async, open);
    auto database = open();
    CHECK(database == worker.get());
}
