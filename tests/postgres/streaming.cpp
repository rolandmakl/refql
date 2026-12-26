#include "check.hpp"
#include "../shared/streaming.hpp"

using test::require;
using namespace refql::postgres;

struct missing_stream_table { int id; };
struct narrowed { std::uint8_t value; };

int main()
{
    auto db = test::open();
    auto base = refql::select<contract::player>().order_by(contract::id.ascending());
    {
        auto tx = require(db.begin_transaction());
        contract::streaming(db);
        auto active_rows = [&] {
            auto mark = require(tx.make_savepoint());
            require(db.execute(R"(DELETE FROM "M10 player" WHERE id = 4)"));
            auto rows = require(refql::stream(db, base));
            CHECK(!mark.rollback() && !mark.commit() && !tx.make_savepoint());
            return rows; // Mark cleanup must wait until the cursor drains.
        }();
        require(active_rows.close());
        CHECK(require(refql::execute(db, base)).size() == 4);
        {
            auto prepared = require(db.prepare("SELECT 1"));
            auto rows = require(refql::stream(db, base));
            CHECK(!db.execute("SELECT 1") && !db.close() && !prepared.execute());
            CHECK(!db.prepare("SELECT 1") && !refql::stream(db, base));
            CHECK(!tx.commit() && !tx.rollback());
            CHECK(require(rows.next())->name == "Ann");
        }
        CHECK(db.execute("SELECT 1"));
        require(db.execute("CREATE TABLE public.narrowed(value smallint)"));
        require(db.execute("INSERT INTO public.narrowed SELECT 300 FROM generate_series(1,10000)"));
        auto bad = require(refql::stream(db, refql::select<narrowed>()));
        CHECK(!bad.next() && !require(bad.next()));
        CHECK(db.execute("SELECT 1"));
    }
    auto missing = refql::select<missing_stream_table>();
    auto failed = require(refql::stream(db, missing));
    auto first = failed.next();
    CHECK(!first && first.error().sqlstate == "42P01");
    auto late = require(refql::stream(db, missing));
    auto closed = late.close();
    CHECK(!closed && closed.error().sqlstate == "42P01");

    auto longer = [&] {
        auto tx = require(db.begin_transaction());
        contract::players(db);
        auto stmt = require(db.prepare("SELECT 2"));
        return require(refql::stream(db, base));
    }();
    CHECK(require(longer.next())->id == 1);
    require(longer.close());
    CHECK(require(db.execute("SELECT * FROM pg_prepared_statements WHERE name LIKE 'refql_%'")).row_count() == 0);
    CHECK(!require(refql::validate_table<contract::player>(db)).valid());
    require(db.close());

    auto detached = [&] {
        auto local = test::open();
        auto tx = require(local.begin_transaction());
        contract::players(local);
        return require(refql::stream(local, base));
    }();
    CHECK(require(detached.next())->id == 1);
    require(detached.close());
}
