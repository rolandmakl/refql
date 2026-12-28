#include "check.hpp"

#include <barrier>
#include <refql/async.hpp>

using namespace refql::postgres;
using test::require;
namespace ra = refql::async;

template<class T>
concept can_submit = requires(ra::pool<connection>& pool, refql::result<T> (*fn)(connection&)) {
    pool.submit(fn);
};

static_assert(can_submit<void> && can_submit<result_buffer>);
static_assert(!can_submit<transaction> && !can_submit<prepared_statement> && !can_submit<row_view>);

int main()
{
    auto db = test::open();
    connection_factory factory{std::getenv("REFQL_TEST_POSTGRES"), "workers"};
    auto workers = require(ra::make_pool(factory, {.workers = 2}));
    std::barrier start{3};
    auto identify = [&](connection& worker) {
        start.arrive_and_wait();
        CHECK(worker.schema() == "workers");
        return worker.backend_pid();
    };
    auto first = workers.submit(identify);
    auto second = workers.submit(identify);
    auto original = require(db.backend_pid());
    CHECK(require(db.execute("SELECT 1")).row_count() == 1);
    start.arrive_and_wait();
    auto a = require(first.get()), b = require(second.get());
    CHECK(a != b && a != original && b != original);

    auto single = require(ra::make_pool(factory));
    auto pid = [](connection& worker) { return worker.backend_pid(); };
    auto before = require(single.submit(pid).get());
    auto failed = single.submit([](connection& worker) { return worker.execute("SELECT 1/0"); }).get();
    CHECK(!failed && failed.error().sqlstate == "22012");
    CHECK(require(single.submit(pid).get()) == before);

    auto aborted = single.submit([](connection& worker) {
        require(worker.execute("BEGIN"));
        return worker.execute("SELECT 1/0");
    }).get();
    CHECK(!aborted && aborted.error().sqlstate == "22012");
    CHECK(require(single.submit(pid).get()) != before);
    auto rows = require(single.submit([](connection& worker) {
        return worker.execute("SELECT 42");
    }).get());
    CHECK(require(read_value<int>(require(rows.row(0)), 0)) == 42);
    auto invalid = ra::make_pool(connection_factory{open_options{.port = -1}});
    CHECK(!invalid && invalid.error().operation == "open");
}
