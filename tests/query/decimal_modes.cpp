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
using amount = refql::money<struct EUR, 2>;

struct m32_job { [[=refql::primary_key{}]] int id; };
struct m32_run
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^m32_job::id}]] int job;
    amount price;
    amount fee;
};

constexpr auto price = refql::field<^^m32_run::price>;
constexpr auto fee = refql::field<^^m32_run::fee>;
constexpr auto runs = refql::to_many(refql::relationship_of<^^m32_run::job>);

auto lookup(amount cutoff)
{
    auto query = refql::dynamic_select<m32_job>();
    query.where_has(runs.where(price + fee < cutoff));
    return query.project(refql::field<^^m32_job::id>);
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
    auto zero = amount{};
    require(pool.submit([&](auto& db) {
        require(refql::create_table<m32_job>(db));
        require(refql::create_table<m32_run>(db));
        require(refql::insert(db, m32_job{1}));
        require(refql::insert(db, m32_run{1,1,zero,amount::from_minor(30)}));
        auto typed = refql::select<m32_job>().where_has(runs.where(price + fee < amount::from_minor(31)));
        CHECK(require(refql::execute(db, typed)).size() == 1);
        return refql::result<void>{};
    }).get());
    CHECK(require(ra::execute(pool, lookup(amount::from_minor(30))).get()).empty());
    CHECK(require(ra::execute(pool, lookup(amount::from_minor(31))).get()) == std::vector<int>{1});

    auto change = refql::dynamic_update<m32_run>();
    auto field = require(change.resolve_as<amount>("fee"));
    auto edit = change.set(fee, field + amount::from_minor(60)).where(price == zero).returning(price + fee);
    CHECK(require(ra::execute(pool, edit).get()).front() == amount::from_minor(90));

    auto make = [](amount increment) {
        return refql::select<m32_run>().project(price + increment);
    };
    auto plan = require(ra::prepare_select(pool, make(amount::from_minor(1))).get());
    CHECK(require(plan.execute(make(amount::from_minor(2))).get()).front() == amount::from_minor(2));
    {
        auto cursor = ra::stream(plan, make(amount::from_minor(3)), {.capacity = 1});
        CHECK(require(cursor.next().get()) == amount::from_minor(3));
        CHECK(!require(cursor.next().get()));
    }
    require(pool.submit([](auto& db) {
        require(db.execute("DROP TABLE m32_run"));
        require(db.execute("DROP TABLE m32_job"));
        return refql::result<void>{};
    }).get());
}
