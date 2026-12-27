#include "check.hpp"

#include <refql/crud.hpp>
#include <refql/query.hpp>

namespace pg = refql::postgres;
using test::require;

struct m16_plan
{
    [[=refql::primary_key{}]] int id;
    int n;
};

int main()
{
    auto db = test::open();
    auto tx = require(db.begin_transaction());
    require(refql::create_table<m16_plan>(db));
    constexpr auto sql = "INSERT INTO public.m16_plan VALUES (1,4)";
    CHECK(!pg::explain(db, "") && !pg::explain(db, sql, {.buffers = true}));
    CHECK(!pg::explain(db, sql, {.format = static_cast<pg::explain_format>(99)}));
    CHECK(!require(pg::explain(db, sql)).empty());
    CHECK(require(db.execute("SELECT * FROM public.m16_plan")).row_count() == 0);
    auto plan = require(pg::explain_analyze(db, sql, {.buffers = true, .format = pg::explain_format::json}));
    CHECK(plan.find("\"Plan\"") != std::string::npos);
    CHECK(require(db.execute("SELECT * FROM public.m16_plan")).row_count() == 1);

    pg::parameter_list params;
    require(pg::bind_value(params, 1, 1));
    auto raw = require(pg::explain(db, "SELECT * FROM public.m16_plan WHERE id=$1", {}, params));
    CHECK(raw.find("m16_plan") != std::string::npos);
    constexpr auto id = refql::field<^^m16_plan::id>;
    auto query = refql::select<m16_plan>().where(id == 1);
    CHECK(require(pg::explain(db, query)).find("m16_plan") != std::string::npos);
    auto dynamic = refql::dynamic_select<m16_plan>().where(id > 0);
    auto projection = require(dynamic.project(require(dynamic.resolve("id"))));
    CHECK(!require(pg::explain(db, projection)).empty());
    constexpr auto recent = refql::cte<m16_plan>;
    auto compound = refql::with(recent.as(query), refql::select(recent).where(id > 0).project(id));
    CHECK(!require(pg::explain_analyze(db, compound, {.buffers = true})).empty());
    CHECK(!pg::explain(db, refql::select<m16_plan>().limit(-1)));
    auto cursor = require(refql::stream(db, query));
    CHECK(!pg::explain(db, query));
    require(cursor.close());
    CHECK(!pg::explain(db, "SELECT 1; SELECT 2"));
    require(tx.rollback());
}
