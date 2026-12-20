#include "check.hpp"
#include <refql/crud.hpp>
#include <refql/query.hpp>
#include <libpq-fe.h>
#include <array>
#include <limits>

using test::require;
using refql::postgres::pipelined;
using refql::postgres::connection;

struct event_row
{
    std::string label;
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    std::optional<int> position;
};

struct only_key
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
};

struct supplied_key { [[=refql::primary_key{}]] int id; };

struct unsupported { using policy_category = unsupported; };

template<class T, class Policy = pipelined>
concept can_pipeline = requires(connection& db, std::vector<T>& rows, Policy options) {
    refql::insert_many(db, rows, options);
    refql::prepare_insert_many<T>(db, 1, options);
};
static_assert(can_pipeline<event_row> && !can_pipeline<supplied_key>);

using pipeline_options = refql::policy_set<pipelined>;
static_assert(can_pipeline<event_row, pipeline_options>);
static_assert(!can_pipeline<supplied_key, pipeline_options>);
static_assert(!can_pipeline<event_row, decltype(pipelined{} | unsupported{})>);
static_assert(!can_pipeline<event_row, decltype(unsupported{} | pipelined{})>);

template<class Policy>
concept count_policy = requires(connection& db, std::vector<event_row>& rows, Policy options) {
    refql::insert_many(db, rows, refql::without_keys | options);
};
static_assert(!can_pipeline<event_row, decltype(pipelined{} | refql::batch_size{})>);
static_assert(!count_policy<pipelined> && !count_policy<pipeline_options>);

void restored(connection& db, PGTransactionStatusType status)
{
    CHECK(db.handle() && PQpipelineStatus(db.handle()) == PQ_PIPELINE_OFF);
    CHECK(!PQisnonblocking(db.handle()) && PQtransactionStatus(db.handle()) == status);
    if (status != PQTRANS_INERROR)
        CHECK(require(db.execute("SELECT 1")).row_count() == 1);
}

std::vector<event_row> events(int n)
{
    std::vector<event_row> rows;
    for (int i = 0; i < n; ++i)
        rows.push_back({"same ' text", -1, i});
    return rows;
}

void ordering(connection& db)
{
    CHECK(require(refql::insert_many(db, events(0), pipelined{})).empty());
    CHECK(!refql::prepare_insert_many<event_row>(db, 0, pipelined{}));
    CHECK(!refql::insert_many(db, events(1), pipelined{}));
    restored(db, PQTRANS_IDLE);
    auto tx = require(db.begin_transaction());
    require(refql::create_table<event_row>(db));
    require(refql::create_table<only_key>(db));
    require(db.execute("ALTER TABLE event_row ALTER COLUMN id SET INCREMENT BY 7"));
    for (int n : {1, 31, 32, 33, 63, 64, 65, 128, 129}) {
        auto rows = events(n);
        rows.back().position.reset();
        auto keys = require(refql::insert_many(db, std::as_const(rows), pipelined{}));
        CHECK(keys.size() == rows.size());
        for (int i = 0; i < n; ++i) {
            if (i)
                CHECK(keys[i] == keys[i - 1] + 7);
            auto stored = require(refql::find<event_row>(db, keys[i]));
            CHECK(stored && stored->label == rows[i].label && stored->position == rows[i].position);
            CHECK(rows[i].id == -1);
        }
        restored(db, PQTRANS_INTRANS);
    }
    std::vector<only_key> defaults(33);
    auto ids = require(refql::insert_many(db, defaults, pipelined{}));
    CHECK(ids.size() == defaults.size() && ids.front() != ids.back());
    auto large = events(33);
    for (auto& row : large)
        row.label.assign(256 * 1024, 'x');
    auto keys = require(refql::insert_many(db, large, pipelined{}));
    CHECK(require(refql::find<event_row>(db, keys.back()))->label == large.back().label);
    require(tx.rollback());
    CHECK(!require(refql::validate_table<event_row>(db)).valid());
}

void windows(connection& db)
{
    static_assert(pipelined{}.window == 64);
    auto tx = require(db.begin_transaction());
    // A bad window must fail locally, even before the table exists.
    auto invalid = refql::insert_many(db, events(1), pipelined{0});
    CHECK(!invalid && invalid.error().sqlstate.empty() && invalid.error().message.contains("window"));
    CHECK(!refql::prepare_insert_many<event_row>(db, 1, pipelined{.window = 0}));
    const auto zero = refql::policy_set{pipelined{0}};
    CHECK(!refql::prepare_insert_many<event_row>(db, 1, zero));
    CHECK(!refql::insert_many(db, events(1), zero));
    CHECK(require(refql::insert_many(db, events(0), zero)).empty());
    restored(db, PQTRANS_INTRANS);
    require(refql::create_table<event_row>(db));

    auto rows = events(8);
    rows[5].label = std::string("a\0b", 3);
    auto exercise = [&](std::size_t width, auto options) {
        require(db.execute("SAVEPOINT window_test"));
        auto policy = options(width);
        auto plan = require(refql::prepare_insert_many<event_row>(db, rows.size(), policy));
        policy = options(64); // The plan must retain its own copy.
        auto failed = plan.execute(rows);
        CHECK(!failed && failed.error().message.contains("input 5:"));
        CHECK(require(refql::list<event_row>(db)).size() == 5 / width * width);
        require(db.execute("ROLLBACK TO window_test"));
        CHECK(!refql::insert_many(db, rows, options(width)));
        CHECK(require(refql::list<event_row>(db)).size() == 5 / width * width);
        require(db.execute("ROLLBACK TO window_test"));
        auto keys = require(plan.execute(events(8)));
        CHECK(keys.size() == rows.size());
        for (int i = 0; i < 8; ++i)
            CHECK(require(refql::find<event_row>(db, keys[i]))->position == i);
        require(db.execute("ROLLBACK TO window_test"));
        require(db.execute("RELEASE window_test"));
    };
    for (std::size_t width : std::array<std::size_t, 5>{1, 2, 3, 8, std::numeric_limits<std::size_t>::max()}) {
        exercise(width, [](std::size_t n) { return pipelined{.window = n}; });
        exercise(width, [](std::size_t n) { return refql::policy_set{pipelined{n}}; });
    }
    require(tx.rollback());
}

void recovery(connection& db)
{
    require(refql::create_table<event_row>(db));
    {
        auto first = require(refql::prepare_insert_many<event_row>(db, 129, pipelined{}));
        static_assert(!std::copy_constructible<decltype(first)>);
        auto plan = std::move(first);
        auto rows = events(129);
        CHECK(!plan.execute(rows));
        auto tx = require(db.begin_transaction());
        CHECK(!first.execute(rows));
        CHECK(!plan.execute(std::span(rows).first(128)));
        auto stream = require(refql::stream(db, refql::select<event_row>()));
        CHECK(!plan.execute(rows));
        CHECK(!refql::insert_many(db, rows, pipelined{}));
        require(stream.close());

        require(db.execute("CREATE UNIQUE INDEX positions ON event_row(position)"));
        require(db.execute("SAVEPOINT before_batch"));
        rows[69].position = 0;
        auto conflict = plan.execute(rows);
        CHECK(!conflict && conflict.error().sqlstate == "23505");
        CHECK(conflict.error().message.contains("input 69:"));
        restored(db, PQTRANS_INERROR);
        CHECK(!plan.execute(rows) && !tx.commit());
        require(db.execute("ROLLBACK TO before_batch"));
        CHECK(require(refql::list<event_row>(db)).empty());

        rows = events(129);
        rows[69].label = std::string("a\0b", 3);
        auto invalid = plan.execute(rows);
        CHECK(!invalid && invalid.error().message.contains("input 69: label"));
        restored(db, PQTRANS_INTRANS);
        CHECK(require(refql::list<event_row>(db)).size() == 64);
        require(db.execute("ROLLBACK TO before_batch"));

        require(db.execute(R"(CREATE FUNCTION skip_event() RETURNS trigger LANGUAGE plpgsql
            AS $$ BEGIN RETURN NULL; END $$)"));
        require(db.execute(R"(CREATE TRIGGER skip BEFORE INSERT ON event_row
            FOR EACH ROW WHEN (NEW.position = 2) EXECUTE FUNCTION skip_event())"));
        rows = events(129);
        auto missing = plan.execute(rows);
        CHECK(!missing && missing.error().message.contains("input 2:"));
        restored(db, PQTRANS_INTRANS);
        // All the other inserts in this window ran. No later window was sent.
        CHECK(require(refql::list<event_row>(db)).size() == 63);
        require(db.execute("ROLLBACK TO before_batch"));

        CHECK(require(plan.execute(rows)).size() == 129);
        require(tx.rollback());
        CHECK(require(refql::list<event_row>(db)).empty());
        auto other = require(db.begin_transaction());
        CHECK(require(plan.execute(rows)).size() == 129);
        require(other.commit());
        CHECK(require(refql::list<event_row>(db)).size() == 129);
    }
    CHECK(require(db.execute("SELECT * FROM pg_prepared_statements WHERE name LIKE 'refql_%'")).row_count() == 0);
    require(db.execute("DROP TABLE event_row"));
}

void mismatches(connection& db)
{
    auto tx = require(db.begin_transaction());
    // An incompatible existing key type fails in the checked decoder.
    require(db.execute("CREATE TABLE only_key (id INTEGER GENERATED BY DEFAULT AS IDENTITY PRIMARY KEY)"));
    auto bad_key = refql::insert_many(db, std::vector<only_key>(3), pipelined{});
    CHECK(!bad_key && bad_key.error().message.contains("input 0:"));
    restored(db, PQTRANS_INTRANS);
    CHECK(require(db.execute("SELECT id FROM only_key")).row_count() == 3);

    // Check parameter OIDs before submitting any part of the window.
    require(db.execute("CREATE TABLE event_row (id BIGINT GENERATED BY DEFAULT AS IDENTITY PRIMARY KEY,"
                       "label TEXT, position BIGINT)"));
    auto malformed = refql::insert_many(db, events(5), pipelined{});
    CHECK(!malformed && malformed.error().message.contains("parameter type mismatch"));
    restored(db, PQTRANS_INTRANS);
    CHECK(require(db.execute("SELECT id FROM event_row")).row_count() == 0);
    require(tx.rollback());
}

void deferred_cleanup(connection& db)
{
    std::optional tx(require(db.begin_transaction()));
    require(refql::create_table<only_key>(db));
    auto table = describe_table(db, std::type_identity<only_key>{});
    auto stmt = require(prepare_ordered_insert(db, table, pipelined{}, refql::ordered_use::prepared));
    std::optional other(require(db.prepare("SELECT 1")));
    auto write = [&](auto&) -> refql::result<void> {
        CHECK(!db.execute("SELECT 1") && !tx->commit() && !other->execute());
        other.reset();
        tx.reset();
        return {};
    };
    auto read = [](const auto&) -> refql::result<void> { return {}; };
    CHECK(!execute_ordered_insert(stmt, {1, write, read}));
    restored(db, PQTRANS_IDLE);
    CHECK(!require(refql::validate_table<only_key>(db)).valid());
    CHECK(require(db.execute("SELECT * FROM pg_prepared_statements WHERE name LIKE 'refql_%'")).row_count() == 1);
}

void disconnect()
{
    auto db = test::open();
    auto tx = require(db.begin_transaction());
    require(refql::create_table<only_key>(db));
    auto plan = require(refql::prepare_insert_many<only_key>(db, 2, pipelined{}));
    // Disconnect only this disposable session, during the exchange itself.
    require(db.execute(R"(CREATE FUNCTION pg_temp.disconnect_self() RETURNS trigger LANGUAGE plpgsql
        AS $$ BEGIN PERFORM pg_terminate_backend(pg_backend_pid()); RETURN NEW; END $$)"));
    require(db.execute(R"(CREATE TRIGGER disconnect BEFORE INSERT ON only_key
        FOR EACH ROW EXECUTE FUNCTION pg_temp.disconnect_self())"));
    CHECK(!plan.execute(std::vector<only_key>(2)));
    CHECK(!db.handle() && !tx.active() && !db.execute("SELECT 1"));
}

int main()
{
    auto db = test::open();
    ordering(db);
    windows(db);
    recovery(db);
    mismatches(db);
    deferred_cleanup(db);
    disconnect();
}
