#ifdef DB_sqlite
#include "../sqlite/check.hpp"
#include <refql/sqlite/pmr.hpp>
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
#include <refql/postgres/pmr.hpp>
namespace driver = refql::postgres;
#endif
#include <refql/pmr.hpp>
#include <limits>

namespace {
using test::require;
using refql::excluded;
struct item {
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"on hand"}]] int units;
    int revision;
    std::string name;
    std::optional<int> adjustment;
};
constexpr auto id = refql::field<^^item::id>;
constexpr auto units = refql::field<^^item::units>;
constexpr auto revision = refql::field<^^item::revision>;
constexpr auto name = refql::field<^^item::name>;
constexpr auto adjustment = refql::field<^^item::adjustment>;

void typed(driver::connection& db)
{
    auto add = [](int amount, int version) {
        return refql::upsert(item{1, amount, version, "new", {}})
            .set(units, units + excluded(units))
            .set(revision, excluded(revision))
            .where(revision < excluded(revision))
            .returning(units, revision, name);
    };
    auto plan = require(refql::prepare_insert(db, add(0, 0)));
    CHECK(require(plan.execute(add(5, 1))).front() == std::tuple(5, 1, "new"));
    CHECK(require(plan.execute(add(3, 2))).front() == std::tuple(8, 2, "new"));
    CHECK(require(plan.execute(add(9, 2))).empty());
    auto base = refql::upsert(item{1, 0, 0, "discarded", {}});
    auto ordinary = require(refql::prepare_insert(db, base.do_nothing()));
    CHECK(require(ordinary.execute(require(refql::dynamic_upsert(base.object, "id")).do_nothing())) == 0);
    CHECK(!ordinary.execute(base.set(units, 0)));
}

void runtime(driver::connection& db)
{
    auto q = require(refql::dynamic_upsert(item{1, 2, 3, "other", {}}, "id"));
    auto stored = require(q.resolve_as<int>("on hand"));
    auto proposed = require(q.resolve_excluded_as<int>("on hand"));
    require(q.set("on hand", (stored + proposed) * 2));
    auto stored_revision = require(q.resolve("revision"));
    auto incoming_revision = require(q.resolve_excluded("revision"));
    require(q.set(stored_revision, incoming_revision));
    q.where(require(stored_revision.less(incoming_revision)));
    CHECK(require(refql::execute(db, q.returning(units))).front() == 20);
}
void conditions(driver::connection& db)
{
    auto incoming = refql::upsert(item{2, 10, 1, "original", 4});
    auto stale = incoming.where(revision < excluded(revision));
    CHECK(require(refql::execute(db, stale)) == 1); // No conflict.
    CHECK(require(refql::execute(db, stale)) == 0);
    CHECK(require(refql::execute(db, incoming)) == 1); // Base unchanged.
    auto next = refql::upsert(item{2, 15, 2, "replacement", {}});
    auto newer = next.where(revision < excluded(revision)).where(excluded(units) > 10);
    CHECK(require(refql::execute(db, newer.returning(name))).front() == "replacement");
    CHECK(require(refql::execute(db, next.where(adjustment < excluded(adjustment)))) == 0);

    // SET expressions read the same old row. Parameter order is record,
    // assignments, predicates and finally RETURNING.
    auto merge = [](int offset, int threshold, std::string_view suffix) {
        return refql::upsert(item{2, 3, 5, "ignored", 1})
            .set(units, (units + excluded(units)) * offset)
            .set(adjustment, units)
            .set(name, refql::concat(name, suffix))
            .set(revision, 9)
            .where((units + 1) > threshold)
            .where(excluded(revision) > revision)
            .returning(units + 3, adjustment, name, revision);
    };
    auto plan = require(refql::prepare_insert(db, merge(1, 0, "")));
    std::pmr::monotonic_buffer_resource arena;
    auto rows = require(plan.execute(merge(2, 15, "!"), refql::pmr::memory_resource{arena}));
    CHECK(rows.size() == 1 && rows.get_allocator().resource() == &arena);
    auto& [total, old, text, version] = rows[0];
    CHECK(total == 39 && old == 15 && text == "replacement!" && version == 9);
    CHECK(text.get_allocator().resource() == &arena);
    CHECK(require(plan.execute(merge(4, 0, "?"))).empty());
    auto clear = next.set(adjustment, std::nullopt).set(name, excluded(name));
    CHECK(!require(refql::execute(db, clear.returning(adjustment))).front());
}

void shapes(driver::connection& db)
{
    auto make = [](std::string_view target, std::string_view source, int extra, bool filter) {
        auto q = refql::dynamic_upsert(item{3, 2, 1, "keep", {}});
        auto input = require(q.resolve_excluded_as<int>(source));
        require(q.set(target, input + extra));
        if (filter) q.where(units > 0);
        return q;
    };
    auto q = make("on hand", "on hand", 4, true);
    auto plan = require(refql::prepare_insert(db, q));
    CHECK(require(plan.execute(q)) == 1);
    CHECK(!plan.execute(make("revision", "on hand", 5, true)));
    CHECK(!plan.execute(make("on hand", "revision", 5, true)));
    CHECK(!plan.execute(make("on hand", "on hand", 5, false)));
    CHECK(!plan.execute(refql::dynamic_upsert(item{})));
    CHECK(require(plan.execute(make("on hand", "on hand", 8, true))) == 1);
    CHECK(require(refql::one(db, refql::select<item>().where(id == 3).project(units))) == 10);

    auto invalid = refql::upsert(item{4, 1, 0, "x", {}}).set(units, 2).dynamic();
    CHECK(!invalid.resolve_excluded("missing"));
    CHECK(!invalid.resolve_excluded_as<double>("on hand"));
    CHECK(!invalid.set("on hand", 3));
    CHECK(!refql::execute(db, invalid));
    auto bad = refql::dynamic_upsert(item{4, 1, 0, "x", {}});
    CHECK(!bad.set("name", excluded(units)));
    CHECK(!refql::prepare_insert(db, bad));
    auto missing = refql::dynamic_upsert(item{4, 1, 0, "x", {}});
    CHECK(!missing.set("missing", 42));
    CHECK(!refql::execute(db, missing));
    auto base = refql::upsert(item{4, 1, 0, "x", {}});
    CHECK(!refql::execute(db, base.do_nothing().set(units, 1)));
    CHECK(!refql::execute(db, base.where(units > 0).do_nothing()));
    CHECK(!require(refql::exists(db, refql::select<item>().where(id == 4))));
}

struct [[=refql::composite_unique{"tenant", "sku"}]] product {
    [[=refql::primary_key{.generated = true}]] std::int64_t key;
    int tenant;
    std::string sku;
    int quantity;
};

void composite(driver::connection& db)
{
    constexpr auto tenant = refql::field<^^product::tenant>;
    constexpr auto sku = refql::field<^^product::sku>;
    constexpr auto quantity = refql::field<^^product::quantity>;
    constexpr auto key = refql::field<^^product::key>;
    require(refql::create_table<product>(db));
    product input{0, 1, "sku", 7};
    auto base = refql::upsert(input, tenant, sku);
    auto prepared = require(refql::prepare_insert(db, base.returning(key)));
    auto first = require(prepared.execute(base.dynamic().returning(key))).front();
    auto q = require(refql::dynamic_upsert(input, std::array{"tenant", "sku"}));
    q.set(quantity, quantity + excluded(quantity));
    CHECK(require(refql::execute(db, q.returning(key, quantity))).front() == std::tuple(first, 14));
    CHECK(!q.set("sku", "different"));
    CHECK(!refql::execute(db, q));
    CHECK(!refql::prepare_insert(db, base.set(tenant, 2)));
}

void recovery(driver::connection& db, auto& tx)
{
    auto command = [](int n) {
        return refql::upsert(item{1, n, 0, "ignored", {}}).set(units, units + excluded(units));
    };
    auto plan = require(refql::prepare_insert(db, command(1)));
    auto mark = require(tx.make_savepoint());
    CHECK(!plan.execute(command(std::numeric_limits<int>::max())));
    require(mark.rollback());
    require(mark.commit());
    CHECK(require(plan.execute(command(1))) == 1);
    CHECK(require(refql::one(db, refql::select<item>().where(id == 1).project(units))) == 21);
}
} // namespace

int main()
{
#ifdef DB_sqlite
    auto db = require(driver::connection::open(":memory:"));
#else
    auto db = test::open();
#endif
    auto tx = require(db.begin_transaction());
    require(refql::create_table<item>(db));
    typed(db);
    runtime(db);
    conditions(db);
    shapes(db);
    composite(db);
    recovery(db, tx);
    require(tx.rollback());
}
