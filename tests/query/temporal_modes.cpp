#ifdef DB_sqlite
#include "../sqlite/check.hpp"
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
namespace driver = refql::postgres;
#endif
#include <refql/relationships.hpp>
#include <refql/async/mapping.hpp>

namespace {
namespace ra = refql::async;
using test::require;
using namespace std::chrono;

struct m31_job { [[=refql::primary_key{}]] int id; };
struct m31_run
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^m31_job::id}]] int job;
    sys_seconds started;
    seconds timeout;
};

constexpr auto started = refql::field<^^m31_run::started>;
constexpr auto timeout = refql::field<^^m31_run::timeout>;
constexpr auto runs = refql::to_many(refql::relationship_of<^^m31_run::job>);

auto lookup(sys_seconds cutoff)
{
    auto query = refql::dynamic_select<m31_job>();
    query.where_has(runs.where(started + timeout < cutoff));
    return query.project(refql::field<^^m31_job::id>);
}

} // namespace

int main()
{
#ifdef DB_sqlite
    auto factory = driver::connection_factory{":memory:"};
#else
    auto info = std::getenv("REFQL_TEST_POSTGRES");
    if (!info || !*info) return 77;
    auto factory = driver::connection_factory{info};
#endif
    auto pool = require(ra::make_pool(factory));
    auto epoch = sys_seconds{};
    require(pool.submit([&](auto& db) {
        require(refql::create_table<m31_job>(db));
        require(refql::create_table<m31_run>(db));
        require(refql::insert(db, m31_job{1}));
        require(refql::insert(db, m31_run{1,1,epoch,30s}));
        auto typed = refql::select<m31_job>().where_has(runs.where(started + timeout < epoch + 31s));
        CHECK(require(refql::execute(db, typed)).size() == 1);
        return refql::result<void>{};
    }).get());
    CHECK(require(ra::execute(pool, lookup(epoch + 30s)).get()).empty());
    CHECK(require(ra::execute(pool, lookup(epoch + 31s)).get()) == std::vector<int>{1});

    auto change = refql::dynamic_update<m31_run>();
    auto field = require(change.resolve_as<seconds>("timeout"));
    auto edit = change.set(timeout, field + 1min).where(started == epoch).returning(started + timeout);
    CHECK(require(ra::execute(pool, edit).get()).front() == epoch + 90s);

    auto make = [](seconds increment) {
        return refql::select<m31_run>().project(started + increment);
    };
    auto plan = require(ra::prepare_select(pool, make(1s)).get());
    CHECK(require(plan.execute(make(2s)).get()).front() == epoch + 2s);
    {
        auto cursor = ra::stream(plan, make(3s), {.capacity = 1});
        CHECK(require(cursor.next().get()) == epoch + 3s);
        CHECK(!require(cursor.next().get()));
    }
    require(pool.submit([](auto& db) {
        require(db.execute("DROP TABLE m31_run"));
        require(db.execute("DROP TABLE m31_job"));
        return refql::result<void>{};
    }).get());
}
