#include "check.hpp"

#include <refql/crud.hpp>
#include <refql/query.hpp>

namespace pg = refql::postgres;
using test::require;
using namespace std::chrono_literals;

struct pg_types
{
    [[=refql::primary_key{}]] int id;
    pg::uuid key;
    pg::json raw;
    pg::jsonb data;
    pg::date day;
    pg::time_of_day time;
    pg::timestamp local;
    pg::timestamptz instant;
    pg::interval duration;
    pg::numeric amount;
    pg::array<std::string> labels;
    std::optional<pg::array<int>> numbers;
    bool operator==(const pg_types&) const = default;
};

int main()
{
    auto db = test::open();
    auto tx = require(db.begin_transaction());
    require(refql::create_table<pg_types>(db));
    CHECK(require(refql::validate_table<pg_types>(db)).valid());
    constexpr auto text = "550e8400-e29b-41d4-a716-446655440000";
    auto key = require(pg::uuid::parse(text));
    CHECK(key.to_string() == text && !pg::uuid::parse("invalid"));
    pg_types value{1, key, {R"({"n":1})"}, {R"({"n": 1})"}, pg::date{std::chrono::days{-1}},
                   {24h}, pg::timestamp{-5us}, pg::timestamptz{501us}, {-1, 2, -320us},
                   {"-123456789012345678901.000567800"}, {{"a", {}, "", "null"}}, {}};
    require(refql::insert(db, value));
    CHECK(*require(refql::find<pg_types>(db, 1)) == value);
    value.numbers = pg::array<int>{};
    value.amount = {"0.00000000001"};
    require(refql::update(db, value));
    auto q = refql::select<pg_types>().where(refql::field<^^pg_types::key> == key);
    CHECK(require(refql::execute(db, q)).at(0) == value);
    auto rows = require(db.execute(R"(SELECT '2000-01-01'::date, '1970-01-01 00:00:00.000050'::timestamp,
        'infinity'::timestamptz, 'infinity'::date, 'NaN'::numeric, '[0:1]={1,2}'::int[],
        ARRAY[[1,2],[3,4]], ARRAY[true,NULL,false], '0.0000'::numeric, interval '1 month 2 days 3 seconds')"));
    auto row = require(rows.row(0));
    CHECK(require(pg::read_value<pg::date>(row, 0)) == pg::date{std::chrono::days{10957}});
    CHECK(require(pg::read_value<pg::timestamp>(row, 1)) == pg::timestamp{50us});
    CHECK(!pg::read_value<pg::timestamptz>(row, 2) && !pg::read_value<pg::date>(row, 3));
    CHECK(!pg::read_value<pg::numeric>(row, 4));
    CHECK(!pg::read_value<pg::array<int>>(row, 5) && !pg::read_value<pg::array<int>>(row, 6));
    CHECK((require(pg::read_value<pg::array<bool>>(row, 7)) == pg::array<bool>{{true, {}, false}}));
    CHECK(require(pg::read_value<pg::numeric>(row, 8)).text == "0.0000");
    CHECK((require(pg::read_value<pg::interval>(row, 9)) == pg::interval{1, 2, 3s}));
    CHECK(!pg::parameters(pg::numeric{"12.3.4"}) && !pg::parameters(pg::time_of_day{-1us}));
    CHECK(!pg::parameters(pg::timestamp::min()) && !pg::parameters(pg::date::max()));
    CHECK(!pg::codec<pg::uuid>::decode("short") && !pg::codec<pg::jsonb>::decode("wrong version"));
    CHECK(!pg::codec<pg::array<int>>::decode("bad"));
    auto bad = db.execute("SELECT $1", require(pg::parameters(pg::jsonb{"{"})));
    CHECK(!bad && bad.error().sqlstate == "22P02");
    require(tx.rollback());
}
