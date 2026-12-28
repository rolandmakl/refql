#include "check.hpp"
#include "../shared/temporary_directory.hpp"

#include <barrier>
#include <latch>
#include <refql/async.hpp>

using namespace refql::sqlite;
using test::require;
namespace ra = refql::async;

template<class T>
concept can_submit = requires(ra::pool<connection>& pool, refql::result<T> (*fn)(connection&)) {
    pool.submit(fn);
};

static_assert(can_submit<void> && can_submit<std::vector<std::string>>);
static_assert(!can_submit<transaction> && !can_submit<statement> && !can_submit<row_view>);
static_assert(!can_submit<std::optional<row_view>> && !can_submit<std::vector<std::string_view>>);

refql::result<int> count(connection& db)
{
    auto stmt = db.prepare("SELECT count(*) FROM t");
    if (!stmt)
        return refql::unexpected(std::move(stmt.error()));
    return read_value<int>(test::next(*stmt), 0);
}

int main()
{
    test::temporary_directory dir;
    auto path = dir.file("workers.db");
    auto db = require(connection::open(path));
    require(db.execute("CREATE TABLE t(id INTEGER)"));
    auto workers = require(ra::make_pool(require(db.factory()), {.workers = 2}));
    std::barrier start{3};
    auto both = [&](connection& worker) -> refql::result<std::thread::id> {
        start.arrive_and_wait();
        CHECK(require(count(worker)) == 0);
        return std::this_thread::get_id();
    };
    auto first = workers.submit(both);
    auto second = workers.submit(both);
    CHECK(require(count(db)) == 0);
    start.arrive_and_wait();
    auto id = require(first.get());
    CHECK(id != std::this_thread::get_id() && id != require(second.get()));
    require(workers.submit([](connection& worker) {
        return worker.execute("INSERT INTO t VALUES (1)");
    }).get());
    CHECK(require(count(db)) == 1);

    auto single = require(ra::make_pool(connection_factory{path}));
    auto dirty = single.submit([](connection& worker) -> refql::result<void> {
        require(worker.execute("BEGIN"));
        return worker.execute("INSERT INTO t VALUES (2)");
    }).get();
    CHECK(!dirty && ra::error_of(dirty.error()) == ra::errc::invalid_session);
    CHECK(require(single.submit(count).get()) == 1);
    require(db.execute("INSERT INTO t VALUES (3)"));
    CHECK(require(single.submit(count).get()) == 2);

    auto memory = require(ra::make_pool(connection_factory{":memory:"}));
    require(memory.submit([](connection& worker) { return worker.execute("CREATE TABLE t(id INTEGER)"); }).get());
    CHECK(require(memory.submit(count).get()) == 0);
    std::latch scanning{1};
    auto scan = memory.schedule([&](connection& worker, std::stop_token stop) -> refql::result<void> {
        auto stmt = require(worker.prepare("WITH RECURSIVE n(i) AS (VALUES(0) UNION ALL "
                                           "SELECT i+1 FROM n WHERE i < 100000000) SELECT sum(i) FROM n"));
        auto guard = require(progress_handler(worker, stop, 100));
        scanning.count_down();
        if (auto row = stmt.step(); !row)
            return refql::unexpected(std::move(row.error()));
        return {};
    });
    scanning.wait();
    CHECK(scan.cancel());
    auto interrupted = scan.get();
    CHECK(!interrupted && interrupted.error().code == SQLITE_INTERRUPT);
    CHECK(require(ra::with_transaction(memory, transaction_mode::immediate, count).get()) == 0);

    auto failed = ra::make_pool(connection_factory{dir.file("missing.db"), {.access = access_mode::read_only}});
    CHECK(!failed && failed.error().operation == "open");
}
