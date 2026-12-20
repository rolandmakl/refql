#include "check.hpp"
#include <refql/crud.hpp>
#include <libpq-fe.h>
#include <array>

using test::require;
using refql::postgres::binary_copy;
using refql::postgres::connection;
constexpr auto options = refql::without_keys | binary_copy{};

struct [[=refql::table{"copy \"items"}]] item
{
    [[=refql::column{"a\"b"}]] std::string label;
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    [[=refql::transient{}]] int scratch;
    std::optional<int> score;
    std::vector<std::byte> bytes;
    bool active;
    double average;
    std::chrono::sys_seconds created;
};

struct supplied_copy
{
    [[=refql::primary_key{}]] int id;
    std::string text;
};

struct defaults
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
};

template<class T, class Policy>
concept accepts = requires(connection& db, const std::vector<T>& rows, Policy policy) {
    refql::insert_many(db, rows, policy);
    refql::prepare_insert_many<T>(db, rows.size(), policy);
};

static_assert(accepts<item, decltype(options)> && accepts<supplied_copy, decltype(options)>);
static_assert(!accepts<defaults, decltype(options)>);
static_assert(!accepts<item, binary_copy> && !accepts<item, refql::policy_set<binary_copy>>);
static_assert(!accepts<item, decltype(options | refql::batch_size{})>);

void roundtrip(connection& db)
{
    const std::array rows{
        item{std::string(200000, 'x'), -1, 23, -15, {std::byte{0}, std::byte{255}}, true, 1.25, {}},
        item{"O'Neil", -1, 42, std::nullopt, {}, false, -0.5, std::chrono::sys_seconds{std::chrono::seconds{91}}}
    };
    CHECK(require(refql::insert_many(db, std::span(rows).first(0), options)) == 0);
    CHECK(!refql::insert_many(db, rows, options));
    CHECK(!refql::prepare_insert_many<item>(db, 0, options));
    auto plan = require(refql::prepare_insert_many<item>(db, 2, binary_copy{} | refql::without_keys));
    static_assert(!std::copy_constructible<decltype(plan)>);
    auto moved = std::move(plan);
    CHECK(!moved.execute(rows) && !db.close());
    auto tx = require(db.begin_transaction());
    require(refql::create_table<item>(db));
    CHECK(!moved.execute(std::span(rows).first(1)));
    CHECK(require(moved.execute(rows)) == 2);
    auto stored = require(refql::list<item>(db));
    CHECK(stored.size() == 2);
    std::ranges::sort(stored, {}, &item::id);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& a = rows[i];
        const auto& b = stored[i];
        CHECK(a.id == -1 && b.id > 0 && b.scratch == 0 && a.label == b.label);
        CHECK(a.score == b.score && a.bytes == b.bytes && a.active == b.active);
        CHECK(a.average == b.average && a.created == b.created);
    }
    require(tx.rollback());
    auto again = require(db.begin_transaction());
    require(refql::create_table<item>(db));
    CHECK(require(moved.execute(rows)) == 2);
    require(again.rollback());
}

void recovery(connection& db)
{
    auto tx = require(db.begin_transaction());
    require(refql::create_table<supplied_copy>(db));
    auto plan = require(refql::prepare_insert_many<supplied_copy>(db, 2, options));
    supplied_copy rows[] = {{1, std::string(100000, 'x')}, {2, std::string("bad\0text", 8)}};
    require(db.execute("SAVEPOINT before_copy"));
    auto invalid = plan.execute(rows);
    CHECK(!invalid && invalid.error().message.contains("input 1: text"));
    CHECK(PQtransactionStatus(db.handle()) == PQTRANS_INERROR);
    require(db.execute("ROLLBACK TO before_copy"));
    CHECK(require(refql::list<supplied_copy>(db)).empty());

    rows[1] = {1, "duplicate"};
    auto conflict = refql::insert_many(db, rows, options);
    CHECK(!conflict && conflict.error().sqlstate == "23505");
    CHECK(!tx.commit());
    require(db.execute("ROLLBACK TO before_copy"));
    CHECK(require(refql::list<supplied_copy>(db)).empty());
    rows[1] = {2, "ok"};
    CHECK(require(plan.execute(rows)) == 2);
    require(db.execute("ROLLBACK TO before_copy"));

    // Text and bytea can carry the same bytes. Verify the actual column OIDs on reuse.
    require(db.execute("ALTER TABLE supplied_copy ALTER COLUMN text TYPE bytea USING text::bytea"));
    auto mismatch = plan.execute(rows);
    CHECK(!mismatch && mismatch.error().message.contains("incompatible COPY type"));
    CHECK(PQtransactionStatus(db.handle()) == PQTRANS_INTRANS);
    require(db.execute("ROLLBACK TO before_copy"));
    require(db.execute(R"(CREATE FUNCTION pg_temp.skip_copy() RETURNS trigger LANGUAGE plpgsql
        AS $$ BEGIN RETURN NULL; END $$)"));
    require(db.execute(R"(CREATE TRIGGER skip BEFORE INSERT ON supplied_copy
        FOR EACH ROW WHEN (NEW.id = 1) EXECUTE FUNCTION pg_temp.skip_copy())"));
    CHECK(require(plan.execute(rows)) == 1);
    CHECK(require(refql::list<supplied_copy>(db)).size() == 1);
    require(tx.rollback());
}

void deferred_cleanup(connection& db)
{
    std::optional tx(require(db.begin_transaction()));
    require(refql::create_table<supplied_copy>(db));
    auto table = describe_table(db, std::type_identity<supplied_copy>{});
    auto plan = require(prepare_streamed_insert(db, table, options));
    require(db.execute("SAVEPOINT before_exception"));
    auto throwing = [](auto&) -> refql::result<void> { throw 42; };
    try {
        (void)execute_streamed_insert(plan, {1, throwing});
        CHECK(false);
    } catch (int value) {
        CHECK(value == 42);
    }
    CHECK(PQtransactionStatus(db.handle()) == PQTRANS_INERROR);
    require(db.execute("ROLLBACK TO before_exception"));
    std::optional other(require(db.prepare("SELECT 1")));
    auto write = [&](auto&) -> refql::result<void> {
        CHECK(!db.execute("SELECT 1") && !tx->commit() && !other->execute());
        other.reset();
        tx.reset();
        return {};
    };
    CHECK(!execute_streamed_insert(plan, {1, write}));
    CHECK(PQtransactionStatus(db.handle()) == PQTRANS_IDLE);
    CHECK(!require(refql::validate_table<supplied_copy>(db)).valid());
    CHECK(require(db.execute("SELECT * FROM pg_prepared_statements WHERE name LIKE 'refql_%'")).row_count() == 0);
}

void disconnect()
{
    auto db = test::open();
    auto tx = require(db.begin_transaction());
    require(refql::create_table<supplied_copy>(db));
    require(db.execute(R"(CREATE FUNCTION pg_temp.disconnect_self() RETURNS trigger LANGUAGE plpgsql
        AS $$ BEGIN PERFORM pg_terminate_backend(pg_backend_pid()); RETURN NEW; END $$)"));
    require(db.execute(R"(CREATE TRIGGER disconnect BEFORE INSERT ON supplied_copy
        FOR EACH ROW EXECUTE FUNCTION pg_temp.disconnect_self())"));
    const supplied_copy rows[] = {{1, "shutdown"}};
    CHECK(!refql::insert_many(db, rows, options));
    CHECK(!db.handle() && !tx.active() && !db.execute("SELECT 1"));
}

int main()
{
    auto db = test::open();
    roundtrip(db);
    recovery(db);
    deferred_cleanup(db);
    disconnect();
}
