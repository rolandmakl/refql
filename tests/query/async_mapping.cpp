#ifdef DB_sqlite
#include "../sqlite/check.hpp"
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
namespace driver = refql::postgres;
#endif
#include <latch>
#include <refql/async/mapping.hpp>

using test::require;
namespace ra = refql::async;

struct [[=refql::table{"refql_async_entry"}]] entry
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    std::string label;
};

constexpr auto id = refql::field<^^entry::id>;
constexpr auto label = refql::field<^^entry::label>;
using pool = ra::pool<driver::connection>;

ra::task<std::string> round_trip(pool& workers)
{
    auto key = co_await ra::insert(workers, entry{0, "awaited"});
    if (!key)
        co_return refql::unexpected(key.error());
    auto found = co_await ra::find<entry>(workers, *key);
    CHECK(found && *found);
    co_return std::move((*found)->label);
}

struct async_line
{
    int price;
    [[=refql::default_value{3}]] int quantity;
    [[=refql::generated_column{refql::field<^^async_line::price> * refql::field<^^async_line::quantity>}]] int total;
};

void partial_inserts(pool& workers)
{
    require(workers.submit([](auto& db) { return refql::create_table<async_line>(db); }).get());
    constexpr auto price = refql::field<^^async_line::price>;
    constexpr auto total = refql::field<^^async_line::total>;
    auto add = refql::insert<async_line>().set(price, 7).returning(total);
    CHECK(require(ra::execute(workers, add).get()).front() == 21);
    auto dynamic = refql::dynamic_insert<async_line>();
    require(dynamic.set("price", 8));
    {
        auto prepared = require(ra::prepare_insert(workers, dynamic.returning(total)).get());
        auto pending = prepared.execute(dynamic.returning(total));
        dynamic.set(refql::field<^^async_line::quantity>, 1);
        CHECK(require(pending.get()).front() == 24);
    }
    require(workers.submit([](auto& db) { return db.execute("DROP TABLE async_line"); }).get());
}

struct async_document
{
    [[=refql::primary_key{}]] int id;
    refql::jsonb data;
};

void documents(pool& workers)
{
    require(workers.submit([](auto& db) { return refql::create_table<async_document>(db); }).get());
    require(ra::insert(workers, async_document{1,refql::jsonb{R"({"n":42})"}}).get());
    auto pending = [&] {
        std::string key = "n";
        return ra::execute(workers, refql::select<async_document>().project(
            refql::json_value<int>(refql::field<^^async_document::data>, {key})));
    }();
    CHECK(require(pending.get()).front() == 42);
    require(workers.submit([](auto& db) { return db.execute("DROP TABLE async_document"); }).get());
}

int main()
{
#ifdef DB_sqlite
    auto workers = require(ra::make_pool(driver::connection_factory{":memory:"}));
#else
    auto info = std::getenv("REFQL_TEST_POSTGRES");
    if (!info || !*info)
        return 77;
    auto workers = require(ra::make_pool(driver::connection_factory{info}));
#endif
    partial_inserts(workers);
    documents(workers);
    require(workers.submit([](auto& db) { return refql::create_table<entry>(db); }).get());
    entry obj{0, "one"};
    auto op = ra::insert(workers, obj);
    obj.label = "changed";
    auto key = require(op.get());
    CHECK(key == 1 && require(ra::find<entry>(workers, key).get())->label == "one");
    obj.id = key;
    CHECK(require(ra::update(workers, obj).get()) == 1);
    auto keys = require(ra::insert_many(workers, std::vector<entry>{{0, "two"}, {0, "three"}}).get());
    CHECK(keys.size() == 2);
    auto ordered = require(ra::find_many<entry>(workers, {keys[1], 97, keys[0], keys[1]}).get());
    CHECK(ordered.size() == 4 && !ordered[1] && ordered[0]->label == "three");
    auto typed = refql::select<entry>().order_by(id.ascending());
    auto projected = require(ra::execute(workers, typed.project(label)).get());
    CHECK(projected.size() == 3 && projected.front() == "changed");
    auto runtime = refql::dynamic_select<entry>();
    auto chosen = require(runtime.resolve("id"));
    runtime.where(require(chosen.greater(1))).order_by(id.ascending());
    auto snapshot = ra::execute(workers, runtime);
    runtime.where(id == -1);
    CHECK(require(snapshot.get()).size() == 2 && require(ra::execute(workers, runtime).get()).empty());
    auto columns = require(typed.project(require(typed.resolve("label")), require(typed.resolve("id"))));
    auto batch = require(ra::execute_batch(workers, columns).get());
    CHECK(batch.size() == 3 && require(batch[0].get(label)) == "changed");
    {
        auto prepared = require(ra::prepare_select(workers, typed).get());
        CHECK(require(prepared.execute(typed).get()).size() == 3);
        auto rows = ra::stream(prepared, typed, {.capacity = 1});
        CHECK(require(rows.next().get())->label == "changed");
        CHECK(require(rows.next().get())->label == "two");
        CHECK(require(rows.next().get())->label == "three");
        CHECK(!require(rows.next().get()));
        CHECK(require(prepared.execute(typed).get()).size() == 3);

        auto lookup = require(ra::prepare_find<entry>(workers).get());
        CHECK(require(lookup.execute(key).get())->label == "changed");
        CHECK(!require(lookup.execute(97).get()));
        auto bulk = require(ra::prepare_find_many<entry>(workers, keys.size()).get());
        auto ordered_keys = require(bulk.execute(keys).get());
        CHECK(ordered_keys[0]->id == keys[0] && ordered_keys[1]->id == keys[1]);
        auto dynamic = require(ra::prepare_select(workers, runtime).get());
        CHECK(require(dynamic.execute(runtime).get()).empty());
        auto other = refql::dynamic_select<entry>();
        CHECK(!dynamic.execute(other).get());
        auto fields = require(ra::prepare_select(workers, columns).get());
        CHECK(require(fields.execute_batch(columns).get()).size() == 3);
        auto selected = ra::stream(workers, columns, {.capacity = 1});
        CHECK(require(require(selected.next().get())->get(label)) == "changed");
        selected.cancel();
        CHECK(require(lookup.execute(keys[0]).get())->label == "two");
        auto change = refql::dynamic_update<entry>();
        change.set(label, "prepared").where(id == key);
        auto edit = require(ra::prepare_update(workers, change).get());
        CHECK(require(edit.execute(change).get()) == 1);
        CHECK(require(lookup.execute(key).get())->label == "prepared");
    }
    {
#ifdef DB_postgres
        auto rows = ra::stream(workers, typed.project(label), {.capacity = 2}, driver::chunked{2});
#else
        auto rows = ra::stream(workers, typed.project(label), {.capacity = 2});
#endif
        CHECK(require(rows.next().get()) == "prepared");
    }
    CHECK(require(ra::execute(workers, refql::dynamic_update<entry>().set(label, "edited").where(id == key)).get()) == 1);
    CHECK(require(ra::execute(workers, refql::erase<entry>().where(id == key)).get()) == 1);
    CHECK(require(ra::update_many(workers, std::vector<entry>{{keys[0], "A"}, {keys[1], "B"}}).get()) == 2);
    CHECK(require(ra::erase_many<entry>(workers, keys).get()) == 2);
    CHECK(require(ra::list<entry>(workers).get()).empty());
    CHECK(require(round_trip(workers).get()) == "awaited");
    auto last = require(ra::list<entry>(workers).get()).at(0);
    CHECK(require(ra::erase<entry>(workers, last.id).get()) == 1);

    auto committed = ra::with_transaction(workers, [](driver::connection& db, auto& tx) -> refql::result<void> {
        auto mark = require(tx.make_savepoint());
        require(refql::insert(db, entry{0, "committed"}));
        return mark.commit();
    });
    require(committed.get());
    std::latch started{1}, finish{1};
    auto aborted = ra::with_transaction(workers, [&](driver::connection& db) -> refql::result<void> {
        require(refql::insert(db, entry{0, "cancelled"}));
        started.count_down();
        finish.wait();
        return {};
    });
    started.wait();
    CHECK(aborted.cancel());
    finish.count_down();
    auto failure = aborted.get();
    CHECK(!failure && ra::error_of(failure.error()) == ra::errc::cancelled);
    CHECK(require(ra::list<entry>(workers).get()).size() == 1);
    require(workers.submit([](auto& db) { return db.execute("DROP TABLE refql_async_entry"); }).get());
}
