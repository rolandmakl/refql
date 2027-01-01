#include "check.hpp"
#include "../../src/postgres/select.hpp"

#include <refql/query.hpp>

namespace {
using test::require;
using amount = refql::decimal<2>;
using refql::rounding;

struct [[=refql::table{"price list"}]] entry
{
    int id;
    [[=refql::column{"unit\"price"}]] std::optional<amount> price;
};

constexpr auto id = refql::field<^^entry::id>;
constexpr auto price = refql::field<^^entry::price>;

std::string render(auto& db, const auto& query)
{
    refql::postgres::parameter_list params;
    auto sources = decltype(query.base)::scope_type::describe_sources(db);
    return require(refql::detail::with_description(query.base, query.projection, sources, [&](auto shape) {
        return refql::postgres::detail::select_statement(shape, params);
    }));
}

auto means(int minimum)
{
    return refql::select<entry>().where(id > 0).project(
        refql::avg<2>(price, rounding::half_even).filter(id >= minimum),
        refql::count(), refql::avg<3>(price), refql::avg<1>(price, rounding::floor));
}

void check_shape(auto& db)
{
    auto query = refql::select<entry>().project(refql::avg<2>(price, rounding::half_even));
    auto sql = render(db, query);
    CHECK(sql.find("SUM(") != sql.npos && sql.find("SUM(") == sql.rfind("SUM("));
    CHECK(sql.find("COUNT(") != sql.npos && sql.find("COUNT(") == sql.rfind("COUNT("));
    CHECK(sql.contains(R"(COUNT(t."unit""price"))"));
    CHECK(sql.contains(R"(pg_typeof((NULL::public."price list")."unit""price"))"));
    auto dynamic = refql::dynamic_select<entry>();
    auto field = require(dynamic.resolve_as<std::optional<amount>>("unit\"price"));
    CHECK(render(db, dynamic.project(refql::avg<2>(field, rounding::half_even))) == sql);
    CHECK(render(db, dynamic.project(refql::sum(field))) == render(db, refql::select<entry>().project(refql::sum(price))));
}

void check_drift(auto& db, auto& tx, auto query)
{
    auto prepared = require(refql::prepare_select(db, query));
    CHECK(require(prepared.execute(query)).front());
    auto mark = require(tx.make_savepoint());
    require(db.execute(R"(ALTER TABLE "price list" ALTER COLUMN "unit""price" TYPE numeric
                            USING "unit""price" + 0.25)"));
    auto rejected = [&] {
        auto point = require(tx.make_savepoint());
        auto result = prepared.execute(query);
        CHECK(!result && result.error().sqlstate == "22P02");
        require(point.rollback());
        require(point.commit());
    };
    rejected();
    require(db.execute(R"(DELETE FROM "price list" WHERE id > 1)"));
    rejected(); // A participating NULL still has the wrong SQL type.
    auto excluded = refql::select<entry>().project(refql::avg<2>(price).filter(id > 1));
    CHECK(!require(refql::execute(db, excluded)).front());
    require(db.execute(R"(DELETE FROM "price list")"));
    CHECK(!require(prepared.execute(query)).front());
    require(mark.rollback());
    require(mark.commit());
    CHECK(require(prepared.execute(query)).front());
}
} // namespace

int main()
{
    auto db = test::open();
    check_shape(db);
    auto tx = require(db.begin_transaction());
    require(refql::create_table<entry>(db));
    require(db.execute(R"(INSERT INTO "price list" VALUES (1,NULL),(2,-125),(3,-128))"));
    auto plan = require(refql::prepare_select(db, means(1)));
    auto [mean, count, finer, coarser] = require(plan.execute(means(1))).front();
    CHECK(mean->raw() == -126 && count == 3 && finer->raw() == -1265 && coarser->raw() == -13);
    CHECK(std::get<0>(require(plan.execute(means(3))).front())->raw() == -128);
    CHECK(!std::get<0>(require(plan.execute(means(4))).front()));
    auto base = refql::select<entry>();
    // Both means must count the rows that actually contributed. The
    // computed input replaces a NULL and has its own bound operand.
    auto mixed = base.project(refql::avg<2>(price, rounding::half_even),
                              refql::avg<2>(refql::coalesce(price, amount::from_raw(1))),
                              refql::sum(price).filter(id == 3));
    auto [plain, replaced, filtered] = require(refql::one(db, mixed)).value();
    CHECK(plain == amount::from_raw(-126) && replaced == amount::from_raw(-84));
    CHECK(filtered == amount::from_raw(-128));
    check_drift(db, tx, base.project(refql::sum(price)));
    check_drift(db, tx, base.project(refql::avg<2>(price, rounding::half_even)));
    require(tx.rollback());
}
