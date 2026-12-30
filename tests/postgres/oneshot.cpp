#include "check.hpp"

#include <libpq-fe.h>
#include <refql/postgres/operations.hpp>

using namespace refql::postgres;
using test::require;

int main()
{
    auto db = test::open();
    require(db.execute("CREATE TEMP TABLE entry(id integer PRIMARY KEY, note text)"));
    auto insert = [&](auto write) {
        auto once = consume_write_handle(require(db.prepare("INSERT INTO entry(id) VALUES($1)")));
        return execute_mutation(once, {{}, write});
    };
    auto add = [&](auto value) {
        return insert([&](parameter_list& params) { return bind_value(params, 1, value); });
    };
    auto clean = [&](int mode) {
        CHECK(PQpipelineStatus(db.handle()) == PQ_PIPELINE_OFF);
        CHECK(PQisnonblocking(db.handle()) == mode);
        CHECK(require(db.execute("SELECT name FROM pg_prepared_statements WHERE name LIKE 'refql_%'"))
                  .row_count() == 0);
    };

    require(db.execute("CREATE TEMP TABLE deferred_entry(id integer UNIQUE DEFERRABLE INITIALLY DEFERRED)"));
    require(db.execute("INSERT INTO deferred_entry VALUES(1)"));
    {
        auto once = consume_write_handle(require(db.prepare("INSERT INTO deferred_entry VALUES(1)")));
        auto empty = [](parameter_list&) -> refql::result<void> { return {}; };
        auto conflict = execute_mutation(once, {{}, empty});
        CHECK(!conflict && conflict.error().sqlstate == "23505");
        clean(0);
    }

    {
        auto once = consume_write_handle(require(db.prepare(
            "INSERT INTO entry(id) SELECT 42 FROM pg_sleep(5)")));
        require(db.execute("SET statement_timeout = '50ms'"));
        auto empty = [](parameter_list&) -> refql::result<void> { return {}; };
        auto cancelled = execute_mutation(once, {{}, empty});
        CHECK(!cancelled && cancelled.error().sqlstate == "57014");
        require(db.execute("RESET statement_timeout"));
        clean(0);
    }

    for (int mode : {0, 1}) {
        CHECK(PQsetnonblocking(db.handle(), mode) == 0);
        auto syntax = db.prepare("SELECT FROM");
        CHECK(!syntax && syntax.error().operation == "prepare" && syntax.error().sqlstate == "42601");
        clean(mode);
        CHECK(require(add(mode)) == 1);
        auto duplicate = add(mode);
        CHECK(!duplicate && duplicate.error().sqlstate == "23505" && duplicate.error().operation == "execute");
        clean(mode);

        auto tx = require(db.begin_transaction());
        CHECK(!add(1.75));
        CHECK(!add(std::optional<double>{}));
        CHECK(!insert([](parameter_list&) -> refql::result<void> { return {}; }));
        CHECK(!insert([](parameter_list& params) { return bind_value(params, 2, 42); }));
        CHECK(!require(db.execute("SELECT id FROM entry WHERE id = 2")).row_count());
        clean(mode);

        auto mark = require(tx.make_savepoint());
        auto conflict = add(mode);
        CHECK(!conflict && conflict.error().sqlstate == "23505");
        CHECK(!tx.commit() && tx.active());
        auto aborted = db.prepare("SELECT 1");
        CHECK(!aborted && aborted.error().sqlstate == "25P02");
        require(mark.rollback());
        require(mark.commit());
        require(tx.commit());
        clean(mode);
    }

    {
        auto reusable = require(db.prepare("SELECT 1"));
        auto once = consume_write_handle(require(db.prepare("INSERT INTO entry VALUES(3,$1) RETURNING note")));
        const std::string text(1024 * 1024, 'x');
        auto write = [&](parameter_list& params) {
            CHECK(!db.execute("SELECT 1"));
            return bind_value(params, 1, text);
        };
        bool called = false;
        auto read = [&](const row_view& row) -> refql::result<void> {
            called = true;
            CHECK(require(read_value<std::string>(row, 0)) == text);
            CHECK(require(reusable.execute()).row_count() == 1);
            return {};
        };
        require(execute_select(once, {{}, write, read}));
        CHECK(called && !once.statement.execute());
        require(reusable.close());
    }
    clean(1);
    {
        std::optional tx(require(db.begin_transaction()));
        CHECK(!insert([&](parameter_list& params) {
            tx.reset();
            return bind_value(params, 1, 4);
        }));
        CHECK(PQtransactionStatus(db.handle()) == PQTRANS_IDLE);
        CHECK(require(db.execute("SELECT id FROM entry")).row_count() == 3);
    }
    clean(1);
    require(db.close());
}
