#include "check.hpp"
#include "../../src/postgres/select.hpp"
#include "../shared/keyset.hpp"

int main()
{
    using namespace keyset_tests;
    auto pages = refql::select<ticket>().order_by(priority.descending()).keyset();
    auto render = [](const auto& query) {
        refql::postgres::parameter_list params;
        return test::require(refql::postgres::detail::select_statement(refql::detail::query_shape(query), params));
    };
    auto next = pages.after(ticket{4, 3, {}, {}});
    auto sql = render(next.limit(10));
    CHECK(sql.contains("LIMIT $3) UNION ALL (SELECT"));
    CHECK(sql.ends_with(R"(ORDER BY "priority" DESC NULLS LAST, "id" ASC LIMIT $3)"));
    CHECK(!render(next).contains("UNION"));
    CHECK(!render(pages.after(ticket{}).limit(10)).contains("UNION"));
    auto db = test::open();
    keyset_tests::run(db);
}
