#include "check.hpp"
#include "../shared/relations.hpp"

#include <algorithm>

namespace pg = refql::postgres;
using test::require;

struct output_row { int n; };

void mapped()
{
    using namespace relations;
    auto info = std::getenv("REFQL_TEST_POSTGRES");
    constexpr auto schema = "M16.\"schema'; --";
    CHECK(!pg::connection::open(info, "") && !pg::connection::open(info, std::string(64, 'x')));
    auto db = require(pg::connection::open(info, schema));
    auto tx = require(db.begin_transaction());
    CHECK(db.schema() == schema && !pg::qualified_name(db, {"", "x"}));
    require(pg::create_schema(db, schema));
    require(db.execute("SET LOCAL search_path TO pg_catalog"));
    require(refql::create_table<department>(db));
    require(refql::create_table<employee>(db));
    CHECK(require(refql::validate_table<employee>(db)).valid());
    CHECK(require(refql::list_tables(db)).size() == 2);
    CHECK(pg::schema_sql<department>(db).front().find(db.schema_prefix()) != std::string::npos);
    require(refql::insert(db, department{1, "Alice"}));
    require(refql::insert(db, employee{3, 1}));
    require(pg::analyze<department>(db));
    require(pg::reindex_table<department>(db));
    CHECK(!pg::vacuum<department>(db));
    std::string copied;
    CHECK(require(pg::copy_to<department>(db, [&](std::string_view chunk) -> refql::result<void> {
        copied += chunk;
        return {};
    })) == 1);
    CHECK(copied == "1\tAlice\n");
    CHECK(require(pg::copy_from<employee>(db, []() -> refql::result<std::optional<std::string>> {
        return std::nullopt;
    })) == 0);
    auto q = refql::select<department>();
    auto plan = require(refql::prepare_select(db, q));
    CHECK(require(plan.execute(q)).at(0).name == "Alice");
    CHECK(!require(pg::explain(db, q)).empty());
    require(refql::create_view(db, q.project<names>()));
    CHECK(require(refql::validate_view<names>(db)).valid());
    constexpr auto dept = refql::field<^^employee::dept>;
    auto grouped = refql::select<employee>().group_by(dept).project<summary>(
        refql::into<^^summary::total>(refql::count()), refql::into<^^summary::dept>(dept));
    require(pg::create_materialized_view(db, grouped, false));
    auto snapshots = require(pg::materialized_views(db));
    CHECK(snapshots.size() == 1 && !snapshots[0].populated);
    CHECK(require(refql::validate_view<summary>(db)).valid());
    CHECK(!pg::refresh_materialized_view<summary>(db, {.concurrently = true, .with_data = false}));
    require(pg::refresh_materialized_view<summary>(db));
    CHECK(require(refql::execute(db, refql::select<summary>())).at(0).total == 1);
    require(refql::insert(db, employee{4, 1}));
    require(pg::refresh_materialized_view<summary>(db));
    CHECK(require(refql::execute(db, refql::select<summary>())).at(0).total == 2);
    auto target = require(pg::qualified_name(db, {std::string(refql::sql_name_of<summary>())}));
    require(db.execute("CREATE UNIQUE INDEX ON " + target + " (dept)"));
    require(pg::refresh_materialized_view<summary>(db, {.concurrently = true}));
    require(pg::drop_materialized_view<summary>(db));
    CHECK(!pg::create_materialized_view(db, {"bad"}, q.limit(1)));
    require(pg::create_materialized_view(db, {"snapshot"}, q.dynamic()));
    require(pg::drop_materialized_view(db, {"snapshot"}));
    require(tx.rollback());
}

void routines(pg::connection& db)
{
    auto tx = require(db.begin_transaction());
    require(db.execute(R"(CREATE FUNCTION public."M16.fn"(int) RETURNS TABLE(n int)
        LANGUAGE SQL AS $$ SELECT generate_series(1, $1) $$)"));
    CHECK(require(pg::call_rows<output_row>(db, {"M16.fn"}, 3)).at(2).n == 3);
    CHECK(!pg::call_scalar<int>(db, {"M16.fn"}, 3));
    CHECK(require(pg::call_scalar<int>(db, {"abs", "pg_catalog"}, -12)) == 12);
    CHECK(!pg::call_scalar<std::string>(db, {"abs", "pg_catalog"}, -12));
    require(db.execute(R"(CREATE PROCEDURE public.m16proc(INOUT s text) LANGUAGE plpgsql
                          AS $$ BEGIN s := s || '!'; END $$)"));
    CHECK(require(pg::call_scalar<int>(db, {"pg_backend_pid", "pg_catalog"})) == require(db.backend_pid()));
    auto params = require(pg::parameters(std::string("'; DROP TABLE x; --")));
    auto rows = require(pg::call_procedure(db, {"m16proc"}, params));
    CHECK(require(pg::read_value<std::string>(require(rows.row(0)), 0)) == "'; DROP TABLE x; --!");
    CHECK(!pg::call_procedure(db, {std::string("x\0y", 3)}));
    require(tx.rollback());
}

void maintenance(pg::connection& db)
{
    require(db.execute("CREATE TEMP TABLE m16_ops (id int PRIMARY KEY)"));
    pg::object_name table{"m16_ops", "pg_temp"};
    auto tx = require(db.begin_transaction());
    CHECK(!pg::vacuum(db, table) && !pg::reindex_table(db, table, true));
    require(pg::analyze(db, table));
    require(pg::reindex_table(db, table));
    require(pg::reindex_index(db, {"m16_ops_pkey", "pg_temp"}));
    CHECK(!pg::create_extension(db, "") && !pg::create_extension(db, "test", ""));
    auto list = require(pg::extensions(db));
    CHECK(!list.empty());
    for (const auto& ext : list) {
        if (ext.name == "hstore" && !ext.installed_version) {
            require(pg::create_extension(db, "hstore", "public"));
            require(pg::update_extension(db, "hstore"));
            require(pg::drop_extension(db, "hstore"));
        }
    }
    require(tx.rollback());
    require(pg::vacuum(db, table, {.analyze = true}));
}

int main()
{
    auto db = test::open();
    CHECK(db.schema() == "public");
    mapped();
    routines(db);
    maintenance(db);
}
