#include "common/dataset.hpp"
#include "backend.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <functional>
#include <optional>
#include <random>
#include <tuple>
#include <vector>

namespace bench::analytics {

constexpr int teams = 1000;
constexpr std::int64_t threshold = 50000;
static_assert(cardinality == 100000 && cardinality / teams >= 3);

struct refql_bench_event
{
    [[=refql::primary_key{}]] int id;
    int team;
    int points;
    int parent;
};

struct totals { int team; std::optional<std::int64_t> total; };
struct ranked { int id; std::int64_t position; };
struct reached { int id; int depth; };
struct [[=refql::sql_view{"bench_previous"}]] previous
{
    int team;
    int id;
    std::optional<std::int64_t> total;
};
struct [[=refql::sql_view{"bench_winners"}]] winner { int id; };

constexpr auto id = refql::field<^^refql_bench_event::id>;
constexpr auto team = refql::field<^^refql_bench_event::team>;
constexpr auto points = refql::field<^^refql_bench_event::points>;
constexpr auto parent = refql::field<^^refql_bench_event::parent>;

void populate(db_type& db)
{
    take(refql::create_table<refql_bench_event>(db));
    std::mt19937 random{42};
    std::vector<refql_bench_event> events;
    events.reserve(cardinality);
    for (int i = 1; i <= cardinality; ++i)
        events.push_back({i, (i - 1) % teams, static_cast<int>(random() % 1000), i / 2});
    take(refql::insert_many(db, events, refql::without_keys | refql::batch_size{128}));
    take(db.execute("CREATE INDEX bench_sequence ON refql_bench_event (team, id, points)"));
    take(db.execute("CREATE INDEX bench_scores ON refql_bench_event (team, points DESC, id)"));
    take(db.execute("CREATE INDEX bench_children ON refql_bench_event (parent, id)"));
    take(db.execute("ANALYZE refql_bench_event"));

    // Ordinary views let the handwritten subqueries use the same prepared
    // projection and result decoder as the equivalent window queries.
    take(db.execute(R"(CREATE VIEW bench_previous AS
        SELECT e.team, e.id, CAST(e.points AS BIGINT) + COALESCE((
            SELECT p.points FROM refql_bench_event p
            WHERE p.team = e.team AND p.id < e.id ORDER BY p.id DESC LIMIT 1
        ), 0) AS total FROM refql_bench_event e)"));

    // One indexed lookup per team per place, including deterministic ties.
    std::string sql = "CREATE VIEW bench_winners AS ";
    for (int place = 0; place < 3; ++place) {
        if (place)
            sql += " UNION ALL ";
        sql += R"(SELECT (SELECT p.id FROM refql_bench_event p WHERE p.team = g.team
                  ORDER BY p.points DESC, p.id LIMIT 1 OFFSET )" + std::to_string(place) +
               ") AS id FROM refql_bench_event g GROUP BY g.team";
    }
    take(db.execute(sql));
}

void measure(db_type& db, std::string name, auto query, const auto& expected, auto compute)
{
    benchmark::RegisterBenchmark(name, [&db, query, expected, compute](benchmark::State& state) {
        auto prepared = take(refql::prepare_select(db, query));
        auto run = [&] { return compute(take(prepared.execute(query))); };
        check(run() == expected);
        for (auto _ : state) {
            auto result = run();
            benchmark::DoNotOptimize(result);
        }
        state.SetItemsProcessed(state.iterations() * cardinality);
        state.counters["output_rows"] = expected.size();
    })->UseRealTime()->Unit(benchmark::kMillisecond);
}

void grouped_totals(db_type& db)
{
    constexpr auto groups = refql::cte<totals>;
    constexpr auto key = groups.column<^^totals::team>();
    constexpr auto value = groups.column<^^totals::total>();
    auto input = refql::select<refql_bench_event>();
    auto grouped = input.group_by(team);
    auto sum = refql::sum(points);
    auto definition = grouped.project<totals>(
        refql::into<^^totals::team>(team), refql::into<^^totals::total>(sum));
    auto query = refql::with(groups.as(definition),
        refql::select(groups).where(value > threshold).order_by(key.ascending()).project(key));
    auto having = grouped.having(sum > threshold).order_by(team.ascending()).project(team);
    auto expected = take(refql::execute(db, having));
    check(!expected.empty() && expected.size() < teams);
    measure(db, "totals/cte", query, expected, std::identity{});
    measure(db, "totals/having", having, expected, std::identity{});
    measure(db, "totals/cpp", input.project(team, points), expected, [](const auto& rows) {
        std::array<std::int64_t, teams> sums{};
        for (auto [group, score] : rows)
            sums.at(group) += score;
        std::vector<int> result;
        for (int i = 0; i < teams; ++i)
            if (sums[i] > threshold)
                result.push_back(i);
        return result;
    });
}

void rolling_sum(db_type& db)
{
    auto input = refql::select<refql_bench_event>().order_by(team.ascending(), id.ascending());
    auto frame = refql::window().partition_by(team).order_by(id.ascending())
        .rows_between(refql::preceding(1), refql::current_row);
    auto query = input.project(id, refql::sum(points).over(frame));
    constexpr auto key = refql::field<^^previous::id>;
    auto lookup = refql::select<previous>()
        .order_by(refql::field<^^previous::team>.ascending(), key.ascending())
        .project(key, refql::field<^^previous::total>);
    auto expected = take(refql::execute(db, lookup));
    check(expected.size() == cardinality);
    measure(db, "rolling/window", query, expected, std::identity{});
    measure(db, "rolling/lookup", lookup, expected, std::identity{});
    measure(db, "rolling/cpp", input.project(team, id, points), expected, [](const auto& rows) {
        std::vector<std::tuple<int, std::optional<std::int64_t>>> result;
        result.reserve(rows.size());
        int last_team = -1;
        std::int64_t last_score = 0;
        for (auto [group, key, score] : rows) {
            result.emplace_back(key, score + (last_team == group ? last_score : 0));
            last_score = score;
            last_team = group;
        }
        return result;
    });
}

void top_three(db_type& db)
{
    auto input = refql::select<refql_bench_event>();
    auto order = refql::window().partition_by(team).order_by(points.descending(), id.ascending());
    constexpr auto scores = refql::cte<ranked>;
    constexpr auto position = scores.column<^^ranked::position>();
    constexpr auto key = scores.column<^^ranked::id>();
    auto ranking = input.project<ranked>(refql::into<^^ranked::id>(id),
        refql::into<^^ranked::position>(refql::row_number().over(order)));
    auto query = refql::with(scores.as(ranking),
        refql::select(scores).where(position <= 3).order_by(key.ascending()).project(key));
    constexpr auto best = refql::field<^^winner::id>;
    auto lookups = refql::select<winner>().order_by(best.ascending()).project(best);
    auto expected = take(refql::execute(db, lookups));
    check(expected.size() == 3 * teams);
    measure(db, "top3/cte_window", query, expected, std::identity{});
    measure(db, "top3/lookups", lookups, expected, std::identity{});
    measure(db, "top3/cpp", input.project(team, id, points), expected, [](const auto& rows) {
        // Keep only three candidates per team. IDs start at one, so zero
        // marks an empty place even when a score is zero.
        struct candidate { int score, key; };
        std::array<std::array<candidate, 3>, teams> leaders{};
        for (auto [group, key, score] : rows) {
            candidate next{score, key};
            for (auto& slot : leaders.at(group)) {
                if (!slot.key || next.score > slot.score || (next.score == slot.score && next.key < slot.key))
                    std::swap(next, slot);
                if (!next.key)
                    break;
            }
        }
        std::vector<int> result;
        result.reserve(3 * teams);
        for (const auto& group : leaders)
            for (auto place : group)
                result.push_back(place.key);
        std::ranges::sort(result);
        return result;
    });
}

void tree_depth(db_type& db)
{
    constexpr auto tree = refql::cte<reached>;
    constexpr auto key = tree.column<^^reached::id>();
    constexpr auto depth = tree.column<^^reached::depth>();
    auto input = refql::select<refql_bench_event>();
    auto root = input.where(parent == 0).project<reached>(
        refql::into<^^reached::id>(id), refql::into<^^reached::depth>(parent));
    auto step = input.inner_join(tree, parent == key).project<reached>(
        refql::into<^^reached::id>(id), refql::into<^^reached::depth>(depth + 1));
    auto query = refql::with(tree.recursive(root, step),
        refql::select(tree).order_by(key.ascending()).project(key, depth));
    std::vector<std::tuple<int, int>> expected;
    for (unsigned i = 1; i <= cardinality; ++i)
        expected.emplace_back(i, std::bit_width(i) - 1);
    measure(db, "depth/recursive_cte", query, expected, std::identity{});
    measure(db, "depth/cpp", input.order_by(id.ascending()).project(id, parent), expected, [](auto rows) {
        // Dense IDs in parent-before-child order allow in-place dynamic programming.
        for (auto& [key, ancestor] : rows)
            if (ancestor)
                ancestor = std::get<1>(rows.at(ancestor - 1)) + 1;
        return rows;
    });
}

} // namespace bench::analytics

int main(int argc, char** argv) try
{
    using namespace bench;
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv))
        return 1;
    database fixture("memory");
    auto& db = fixture.db;
    auto tx = take(db.begin_transaction());
    analytics::populate(db);
    analytics::grouped_totals(db);
    analytics::rolling_sum(db);
    analytics::top_three(db);
    analytics::tree_depth(db);
    check(benchmark::RunSpecifiedBenchmarks() > 0);
    benchmark::Shutdown();
    take(tx.rollback());
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
