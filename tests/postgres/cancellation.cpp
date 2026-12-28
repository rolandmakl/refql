#include "check.hpp"

#include <thread>
#include <refql/async.hpp>

using namespace refql::postgres;
using namespace std::chrono_literals;
using test::require;

static_assert(!std::copy_constructible<cancellation>);

namespace {

// Synchronize with the actual query on a second connection. Never access
// the target PGconn on the requesting thread.
void wait_for_sleep(int pid)
{
    auto observer = test::open();
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    parameter_list params;
    require(bind_value(params, 1, pid));
    while (std::chrono::steady_clock::now() < deadline) {
        auto status = require(observer.execute(
            "SELECT 1 FROM pg_stat_activity WHERE pid = $1 AND wait_event = 'PgSleep'", params));
        if (status.row_count() == 1)
            return;
        std::this_thread::sleep_for(2ms);
    }
    CHECK(false);
}

} // namespace

int main()
{
    auto db = test::open();
    auto pid = require(db.backend_pid());
    require(set_statement_timeout(db, 12s));
    {
        auto tx = require(db.begin_transaction());
        std::jthread worker([pid, handle = require(cancellation_handle(db))]() mutable {
            wait_for_sleep(pid);
            require(handle.cancel());
            CHECK(!handle.cancel());
        });
        auto stopped = db.execute("SELECT pg_sleep(10)");
        worker.join();
        CHECK(!stopped && is_query_canceled(stopped.error()) && !tx.commit());
        require(tx.rollback());
    }
    CHECK(db.execute("SELECT 1"));
    std::stop_source source;
    {
        std::jthread worker([&] {
            wait_for_sleep(pid);
            source.request_stop();
        });
        auto stopped = execute_cancellable(db, "SELECT pg_sleep(10)", source.get_token());
        CHECK(!stopped && is_query_canceled(stopped.error()));
    }
    CHECK(db.execute("SELECT 1"));
    require(db.execute("CREATE TEMP TABLE m16_skip (id integer)"));
    CHECK(!execute_cancellable(db, "INSERT INTO m16_skip VALUES (1)", source.get_token()));
    CHECK(require(db.execute("SELECT * FROM m16_skip")).row_count() == 0);
    parameter_list params;
    require(bind_value(params, 1, 17));
    source = std::stop_source{};
    auto rows = require(execute_cancellable(db, "SELECT $1::integer", source.get_token(), params));
    CHECK(require(read_value<int>(require(rows.row(0)), 0)) == 17);
    auto error = execute_cancellable(db, "SELECT 1/0", source.get_token());
    CHECK(!error && error.error().sqlstate == "22012");
    CHECK(db.execute("SELECT 1"));
    auto workers = require(refql::async::make_pool(connection_factory{std::getenv("REFQL_TEST_POSTGRES")}));
    auto identify = [](connection& session) { return session.backend_pid(); };
    auto worker_pid = require(workers.schedule(identify).get());
    auto sleep = workers.schedule([](connection& session, std::stop_token stop) {
        return execute_cancellable(session, "SELECT pg_sleep(10)", stop);
    });
    wait_for_sleep(worker_pid);
    CHECK(sleep.cancel());
    auto cancelled = sleep.get();
    CHECK(!cancelled && is_query_canceled(cancelled.error()));
    CHECK(require(refql::async::with_transaction(workers, transaction_options{}, identify).get()) == worker_pid);
    require(db.close());
    CHECK(!cancellation_handle(db));
}
