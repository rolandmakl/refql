#include "check.hpp"
#include "../shared/query.hpp"
#include "../../src/postgres/select.hpp"

int main()
{
    auto db = test::open();
    auto tx = test::require(db.begin_transaction());
    contract::query(db);
    refql::postgres::parameter_list params;
    auto ordered = refql::select<contract::player>()
        .order_by(contract::score.descending(), contract::id.ascending());
    auto sql = test::require(refql::postgres::detail::select_statement(ordered.description, params));
    CHECK(sql.ends_with(R"(ORDER BY t."score" DESC NULLS LAST, t."id" ASC)"));
    CHECK(!test::require(refql::execute(db, ordered)).back().score);
    auto large = refql::select<contract::player>().where(contract::id.in(std::vector<int>(65536, 1)));
    CHECK(!refql::execute(db, large));
    CHECK(db.execute("SELECT 1"));
}
