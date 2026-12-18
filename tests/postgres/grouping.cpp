#include "check.hpp"
#include "../shared/grouping.hpp"

int main()
{
    auto db = test::open();
    auto tx = test::require(db.begin_transaction());
    contract::grouping(db);
    auto rows = test::require(db.execute(R"(SELECT p.name, count(*), sum(c.id), avg(c.id)::float8
        FROM public.employee p LEFT JOIN public.employee c ON p.id = c.manager
        WHERE p.id > 0 GROUP BY p.id, p.name HAVING count(c.id) >= 1 AND sum(c.id) > 3
        ORDER BY count(c.id) DESC LIMIT 1 OFFSET 1)"));
    auto row = test::require(rows.row(0));
    CHECK(test::require(refql::postgres::read_value<std::string>(row, 0)) == "Bob");
    CHECK(test::require(refql::postgres::read_value<std::int64_t>(row, 2)) == 4);
    CHECK(test::require(refql::postgres::read_value<double>(row, 3)) == 4.0);
}
