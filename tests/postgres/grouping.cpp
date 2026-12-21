#include "check.hpp"
#include "../shared/grouping.hpp"
#include "../../src/postgres/select.hpp"

namespace {

// Verify the planner-facing SQL independently of PostgreSQL's choice of plan.
std::string render(const auto& query)
{
    auto description = refql::detail::query_shape(query.base);
    description.projection = query.projection.fields();
    refql::postgres::parameter_list params;
    return test::require(refql::postgres::detail::select_statement(description, params));
}

void ordering(refql::postgres::connection& db)
{
    using namespace contract;
    using test::require;
    auto inner = refql::select(parent).inner_join(child, owner)
        .order_by(boss.ascending(), member.descending()).project(member);
    CHECK(render(inner).ends_with(R"(ORDER BY t."id" ASC, t1."id" DESC)"));

    constexpr auto child_name = child.column<^^employee::name>();
    auto names = refql::select(parent).inner_join(child, owner).dynamic()
        .order_by(label.ascending(), child_name.descending(), owner.ascending()).project(label);
    CHECK(render(names).ends_with(R"(ORDER BY t."name" ASC, t1."name" DESC, t1."manager" ASC NULLS FIRST)"));
    auto outer = joined.order_by(child_name.descending()).project(child_name);
    CHECK(render(outer).ends_with(R"(ORDER BY t1."name" DESC NULLS LAST)"));
    CHECK(!require(refql::execute(db, outer)).back());

    auto mixed = joined.dynamic().order_by(boss.descending(), member.ascending()).project(member);
    CHECK(render(mixed).ends_with(R"(ORDER BY t."id" DESC, t1."id" ASC NULLS FIRST)"));
    auto asc = joined.order_by(member.ascending()).project(member);
    auto desc = joined.order_by(member.descending()).project(member);
    using keys = std::vector<std::optional<int>>;
    CHECK((require(refql::execute(db, asc)) == keys{{}, {}, 2, 3, 4}));
    CHECK((require(refql::execute(db, desc)) == keys{4, 3, 2, {}, {}}));

    auto grouped = joined.group_by(boss).order_by(refql::min(boss).descending()).project(boss);
    CHECK(render(grouped).ends_with(" DESC NULLS LAST"));
}

} // namespace

int main()
{
    auto db = test::open();
    auto tx = test::require(db.begin_transaction());
    contract::grouping(db);
    ordering(db);
    auto rows = test::require(db.execute(R"(SELECT p.name, count(*), sum(c.id), avg(c.id)::float8
        FROM public.employee p LEFT JOIN public.employee c ON p.id = c.manager
        WHERE p.id > 0 GROUP BY p.id, p.name HAVING count(c.id) >= 1 AND sum(c.id) > 3
        ORDER BY count(c.id) DESC LIMIT 1 OFFSET 1)"));
    auto row = test::require(rows.row(0));
    CHECK(test::require(refql::postgres::read_value<std::string>(row, 0)) == "Bob");
    CHECK(test::require(refql::postgres::read_value<std::int64_t>(row, 2)) == 4);
    CHECK(test::require(refql::postgres::read_value<double>(row, 3)) == 4.0);
}
