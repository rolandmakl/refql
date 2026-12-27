#include "check.hpp"

#include <chrono>
#include <libpq-fe.h>

using namespace refql::postgres;
using namespace std::chrono_literals;
using test::require;

namespace {

std::string value(connection& db, const char* text)
{
    auto rows = require(db.execute(text));
    return require(read_value<std::string>(require(rows.row(0)), 0));
}

void options(connection& db)
{
    CHECK(require(db.server_version()) == PQserverVersion(db.handle()));
    CHECK(require(db.backend_pid()) == PQbackendPID(db.handle()));
    CHECK(require(db.ssl_in_use()) == (PQsslInUse(db.handle()) != 0));
    CHECK(require(db.transaction_status()) == transaction_state::idle);
    CHECK(!connection::open({.port = -1}));
    CHECK(!connection::open({.port = 65536}));
    CHECK(!connection::open({.database = std::string("bad\0name", 8)}));
    CHECK(!connection::open({.connect_timeout = -1s}));
    CHECK(!connection::open({.application_name = std::string(64, 'x')}));

    auto other = require(connection::open({
        .host = require(db.host()),
        .port = std::stoi(require(db.port())),
        .database = require(db.database()),
        .user = require(db.user()),
        .application_name = "refql M16",
        .connect_timeout = 5s,
        .password = PQpass(db.handle())
    }));
    CHECK(require(other.backend_pid()) != require(db.backend_pid()));
    CHECK(require(get_application_name(other)) == "refql M16");
    CHECK(value(other, "SHOW client_encoding") == "UTF8");
    auto moved = std::move(other);
    CHECK(!other.host() && !other.transaction_status() && !other.ssl_in_use());
    require(moved.close());
    CHECK(!moved.server_version() && !moved.user() && !moved.backend_pid());
}

void transactions(connection& db)
{
    CHECK(!db.begin_transaction({.deferrable = true}));
    CHECK(!db.begin_transaction({.isolation = isolation_level::serializable,
                                 .access = access_mode::read_write, .deferrable = true}));
    CHECK(!db.begin_transaction({.isolation = static_cast<isolation_level>(99)}));
    CHECK(require(db.transaction_status()) == transaction_state::idle);
    {
        auto tx = require(db.begin_transaction({.isolation = isolation_level::serializable,
                                                .access = access_mode::read_only, .deferrable = true}));
        CHECK(require(db.transaction_status()) == transaction_state::in_transaction);
        CHECK(value(db, "SHOW transaction_isolation") == "serializable");
        CHECK(value(db, "SHOW transaction_read_only") == "on");
        CHECK(value(db, "SHOW transaction_deferrable") == "on");
        auto mark = require(tx.make_savepoint());
        auto write = db.execute("CREATE TABLE public.m16_forbidden(id int)");
        CHECK(!write && write.error().sqlstate == "25006");
        CHECK(require(db.transaction_status()) == transaction_state::failed && !tx.commit());
        require(mark.rollback());
        require(mark.commit());
        require(tx.commit());
    }
    require(db.execute("SET default_transaction_deferrable = on"));
    {
        auto tx = require(db.begin_transaction());
        CHECK(value(db, "SHOW transaction_deferrable") == "on");
    }
    {
        auto tx = require(db.begin_transaction({.isolation = isolation_level::repeatable_read,
                                                .access = access_mode::read_write, .deferrable = false}));
        CHECK(value(db, "SHOW transaction_deferrable") == "off");
        CHECK(value(db, "SHOW transaction_isolation") == "repeatable read");
        CHECK(value(db, "SHOW transaction_read_only") == "off");
        CHECK(!db.begin_transaction());
    }
    require(db.execute("RESET default_transaction_deferrable"));
    CHECK(require(db.transaction_status()) == transaction_state::idle);
}

void settings(connection& db)
{
    CHECK(!set_lock_timeout(db, 100ms, setting_scope::transaction));
    CHECK(!set_statement_timeout(db, -1ms));
    CHECK(!set_lock_timeout(db, std::chrono::milliseconds::max()));
    CHECK(!set_application_name(db, std::string("a\0b", 3)));
    require(set_statement_timeout(db, 10s));
    require(set_idle_transaction_timeout(db, 30s));
    require(set_lock_timeout(db, 2s));
    require(set_application_name(db, "worker'; SELECT 42; --"));
    CHECK(require(get_application_name(db)) == "worker'; SELECT 42; --");
    CHECK(require(get_idle_transaction_timeout(db)) == 30s);
    CHECK(require(get_lock_timeout(db)) == 2s);
    CHECK(require(get_statement_timeout(db)) == 10s);
    auto tx = require(db.begin_transaction());
    require(set_statement_timeout(db, 20ms, setting_scope::transaction));
    require(set_application_name(db, "local", setting_scope::transaction));
    CHECK(require(get_application_name(db)) == "local");
    auto expired = db.execute("SELECT pg_sleep(1)");
    CHECK(!expired && is_query_canceled(expired.error()));
    require(tx.rollback());
    CHECK(require(get_statement_timeout(db)) == 10s);
    CHECK(require(get_application_name(db)) == "worker'; SELECT 42; --");
    auto second = require(db.begin_transaction());
    require(set_lock_timeout(db, 0ms, setting_scope::transaction));
    CHECK(require(get_lock_timeout(db)) == 0ms);
    require(second.commit());
    CHECK(require(get_lock_timeout(db)) == 2s);
}

void messages(connection& db)
{
    auto saved = [&] {
        require(db.execute("CREATE TEMP TABLE m16_errors(id INT CONSTRAINT m16_pk PRIMARY KEY)"));
        require(db.execute("INSERT INTO m16_errors VALUES (1)"));
        auto duplicate = db.execute("INSERT INTO m16_errors VALUES (1)");
        CHECK(!duplicate && is_unique_violation(duplicate.error()));
        return duplicate.error();
    }();
    auto invalid = db.execute("SELECT missing_m16");
    CHECK(!invalid && diagnostics_of(invalid.error())->position == 8);
    auto local = db.execute("");
    CHECK(!local && !diagnostics_of(local.error()));
    auto info = diagnostics_of(saved);
    CHECK(info && info->table == "m16_errors" && info->constraint == "m16_pk");
    CHECK(info->severity == "ERROR" && !info->schema.empty() && info->sqlstate == "23505");
    CHECK(!is_serialization_failure(saved));
    auto conflict = db.execute("DO $$ BEGIN RAISE SQLSTATE '40001' USING HINT='retry later'; END $$");
    CHECK(!conflict && is_serialization_failure(conflict.error()));
    CHECK(diagnostics_of(conflict.error())->hint == "retry later");
    diagnostics notice;
    require(db.execute("SET client_min_messages TO notice"));
    {
        auto guard = require(notice_handler(db, [&](const diagnostics& n) { notice = n; }));
        auto moved = std::move(guard);
        CHECK(!db.close() && !notice_handler(db, [](const auto&) {}));
        require(db.execute("DO $$ BEGIN RAISE NOTICE 'hello' USING DETAIL='message detail'; END $$"));
        CHECK(!moved.failed());
    }
    CHECK(notice.message == "hello" && notice.detail == "message detail" && notice.severity == "NOTICE");
    {
        auto guard = require(notice_handler(db, [](auto&) { throw 1; }));
        require(db.execute("DO $$ BEGIN RAISE NOTICE 'ignored'; END $$"));
        CHECK(guard.failed());
    }
    require(db.execute("DO $$ BEGIN RAISE NOTICE 'restored'; END $$"));
}

} // namespace

int main()
{
    auto db = test::open();
    options(db);
    transactions(db);
    settings(db);
    messages(db);
    require(db.close());
}
