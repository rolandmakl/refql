#include "check.hpp"
#include <refql/query.hpp>

using test::require;
using refql::field;

struct amounts
{
    std::int64_t large;
    std::uint8_t small;
    float rate;
    std::chrono::sys_seconds created;
    std::string label;
};

int main()
{
    auto db = test::open();
    auto tx = require(db.begin_transaction());
    require(refql::create_table<amounts>(db));
    auto base = refql::select<amounts>();
    auto total = refql::sum(field<^^amounts::large>);
    auto small = field<^^amounts::small>;
    auto rate = field<^^amounts::rate>;
    auto created = field<^^amounts::created>;
    auto query = base.project(refql::count(), total, refql::avg(small), refql::sum(rate));
    auto empty = require(refql::execute(db, query)).at(0);
    CHECK(std::get<0>(empty) == 0 && !std::get<1>(empty) && !std::get<2>(empty));
    require(db.execute(R"(INSERT INTO public.amounts VALUES
        (9223372036854775807, 255, 1.5, '2000-01-01 UTC', 'a'),(0, 0, 2.5, '2001-01-01 UTC', 'b'))"));
    auto values = require(refql::execute(db, query)).at(0);
    CHECK(std::get<1>(values) == std::numeric_limits<std::int64_t>::max());
    CHECK(std::get<2>(values) == 127.5 && std::get<3>(values) == 4.0);
    auto bounds = base.project(refql::min(created), refql::max(rate), refql::min(field<^^amounts::label>));
    auto row = require(refql::execute(db, bounds)).at(0);
    CHECK(std::get<0>(row) && std::get<1>(row) == 2.5f && std::get<2>(row) == "a");

    auto fails = [&](std::string_view update, auto expression, std::string_view sqlstate) {
        require(db.execute("SAVEPOINT invalid"));
        require(db.execute(update));
        auto cursor = require(refql::stream(db, base.project(expression)));
        auto error = cursor.next();
        CHECK(!error && error.error().sqlstate == sqlstate);
        require(db.execute("ROLLBACK TO invalid"));
        require(db.execute("RELEASE invalid"));
    };
    fails("UPDATE public.amounts SET large = 1 WHERE large = 0", total, "22003");
    fails("UPDATE public.amounts SET small = -1 WHERE small = 0", refql::max(small), "22P02");
    fails("UPDATE public.amounts SET rate = 'NaN'", refql::min(rate), "22P02");
    fails("UPDATE public.amounts SET created = created + interval '0.1 second'",
          refql::min(created), "22P02");
}
