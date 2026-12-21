#include "check.hpp"
#include "../../src/postgres/select.hpp"

#include <refql/crud.hpp>
#include <refql/query.hpp>

#include <limits>

namespace {

using test::require;

struct [[=refql::composite_index{"group\"no", "id"}]] guard_entry
{
    [[=refql::primary_key{}]] std::int64_t id;
    [[=refql::column{"group\"no"}]] int group;
    std::optional<int> score;
    std::string label;
    bool operator==(const guard_entry&) const = default;
};

constexpr auto id = refql::field<^^guard_entry::id>;
constexpr auto group = refql::field<^^guard_entry::group>;
constexpr auto score = refql::field<^^guard_entry::score>;
constexpr auto label = refql::field<^^guard_entry::label>;

auto ascending(int x, int y, std::int64_t z)
{
    return refql::select<guard_entry>().where(group > x || (group == y && id > z))
        .order_by(group.ascending(), id.ascending()).limit(5);
}

auto descending(int x, int y, std::int64_t z)
{
    auto query = refql::dynamic_select<guard_entry>();
    auto team = require(query.resolve("group\"no"));
    auto key = require(query.resolve("id"));
    query.where(require(team.less(x)) || (require(team.equal(y)) && require(key.less(z))))
        .order_by(team.descending(), key.descending()).limit(5);
    return query;
}

std::string render(const auto& query)
{
    refql::postgres::parameter_list params;
    return require(refql::postgres::detail::select_statement(refql::detail::query_shape(query), params));
}

void check_rendering()
{
    auto forward = render(ascending(3, 1, 7));
    CHECK(forward.contains(R"((t."group""no" > $1 OR (t."group""no" = $2 AND t."id" > $3)))"));
    CHECK(forward.ends_with(R"( AND (t."group""no", t."id") > (LEAST($1, $2), $3) ORDER BY t."group""no" ASC, t."id" ASC LIMIT $4)"));
    CHECK(render(descending(1, 3, 7)).ends_with(
        R"( AND (t."group""no", t."id") < (GREATEST($1, $2), $3) ORDER BY t."group""no" DESC, t."id" DESC LIMIT $4)"));

    auto unchanged = [](const auto& query) {
        auto sql = render(query);
        CHECK(!sql.contains("LEAST(") && !sql.contains("GREATEST("));
    };
    auto base = refql::select<guard_entry>();
    auto filter = base.where(group > 1 || (group == 1 && id > 3));
    unchanged(filter.order_by(group.ascending(), id.ascending()));
    unchanged(ascending(1, 1, 3).offset(0));
    unchanged(filter.order_by(group.ascending(), id.descending()).limit(5));
    unchanged(filter.order_by(group.descending(), id.descending()).limit(5));
    unchanged(filter.order_by(group.ascending()).limit(5));
    unchanged(base.where(id > 1 || (id == 1 && group > 3))
        .order_by(id.ascending(), group.ascending()).limit(5));
    unchanged(base.where(id > 1 || (id == 1 && id > 3))
        .order_by(id.ascending(), id.ascending()).limit(5));
    unchanged(base.where(group > 1 || (group == 2 && id >= 3))
        .order_by(group.ascending(), id.ascending()).limit(5));
    unchanged(base.where(group > 1 || (score == 2 && id > 3))
        .order_by(group.ascending(), id.ascending()).limit(5));
    unchanged(base.where(score > 1 || (score == 2 && id > 3))
        .order_by(score.ascending(), id.ascending()).limit(5));
    unchanged(base.where(label > "a" || (label == "a" && id > 3))
        .order_by(label.ascending(), id.ascending()).limit(5));
    unchanged(ascending(1, 1, 3).where(id > 0));
    unchanged(base.order_by(group.ascending()).keyset().after(guard_entry{}).limit(5));
}

} // namespace

int main()
{
    check_rendering();
    auto db = test::open();
    auto tx = require(db.begin_transaction());
    require(refql::create_table<guard_entry>(db));
    std::vector<guard_entry> rows;
    for (int team = -2; team <= 2; ++team)
        for (int i = 1; i <= 3; ++i)
            rows.push_back({team * 3 + i, team, {}, "row"});
    require(refql::insert_many(db, rows, refql::without_keys));
    require(db.execute("SET LOCAL plan_cache_mode = force_generic_plan"));
    auto verify = [&](auto build, refql::sort_direction direction) {
        const bool reverse = direction == refql::sort_direction::descending;
        auto later = [reverse](auto a, auto b) { return reverse ? a < b : a > b; };
        auto plan = require(refql::prepare_select(db, build(0, 0, 0)));
        for (int x : {-2, 0, 2}) {
            for (int y : {-2, 0, 2}) {
                for (std::int64_t z : {std::numeric_limits<std::int64_t>::min(), std::int64_t{2},
                                       std::numeric_limits<std::int64_t>::max()}) {
                    std::vector<guard_entry> expected;
                    for (auto& row : rows)
                        if (later(row.group, x) || (row.group == y && later(row.id, z)))
                            expected.push_back(row);
                    if (reverse)
                        std::ranges::reverse(expected);
                    if (expected.size() > 5)
                        expected.resize(5);
                    auto query = build(x, y, z);
                    CHECK(require(refql::execute(db, query)) == expected);
                    CHECK(require(plan.execute(query)) == expected);
                }
            }
        }
    };
    verify(ascending, refql::sort_direction::ascending);
    verify(descending, refql::sort_direction::descending);
    require(tx.rollback());
}
