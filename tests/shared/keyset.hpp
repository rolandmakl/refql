#ifndef REFQL_TEST_KEYSET_H
#define REFQL_TEST_KEYSET_H

#include <refql/crud.hpp>
#include <refql/query.hpp>
#include <refql/tag.hpp>

namespace keyset_tests {

struct [[=refql::composite_index{refql::desc("display name"), refql::asc("id")},
         =refql::composite_index{refql::asc("priority"), refql::desc("team"), "display name", "id"},
         =refql::composite_index{refql::desc("team"), refql::asc("priority"), "id"},
         =refql::composite_index{refql::desc("priority"), "id"}]] ticket
{
    std::optional<int> priority;
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"display name"}]] std::string name;
    std::optional<std::string> team;
    bool operator==(const ticket&) const = default;
};
struct triple
{
    int region;
    std::string label;
    [[=refql::primary_key{}]] int id;
    bool operator==(const triple&) const = default;
};
struct keyless { int id; };

constexpr auto id = refql::field<^^ticket::id>;
constexpr auto name = refql::field<^^ticket::name>;
constexpr auto priority = refql::field<^^ticket::priority>;
constexpr auto team = refql::field<^^ticket::team>;
constexpr auto source = refql::source<ticket, refql::tag<>>;

template<class Q>
concept pageable = requires(Q q) { q.keyset(); };
template<class Q, class T>
concept resumable = requires(Q q, T last) { q.after(last); };
template<class Q>
concept reorderable = requires(Q q) { q.order_by(id.descending()); };

static_assert(!pageable<decltype(refql::select<keyless>())>);
static_assert(!pageable<decltype(refql::select<ticket>().offset(1))>);
static_assert(!pageable<decltype(refql::select<ticket>().order_by(id.ascending(), name.descending()))>);
static_assert(!pageable<decltype(refql::select<ticket>().order_by(team.ascending(), team.descending()))>);
static_assert(!pageable<decltype(refql::select<ticket>().group_by(id))>);
using first = decltype(refql::select<ticket>().keyset());
static_assert(!reorderable<first>);
static_assert(!resumable<first, keyless>);
static_assert(!resumable<decltype(std::declval<first>().after(ticket{})), ticket>);

void run(auto& db)
{
    using test::require;
    auto tx = require(db.begin_transaction());
    require(refql::create_table<ticket>(db));
    const ticket rows[] = {
        {2, 8, "C", {}}, {{}, 5, "A", "two"}, {2, 4, "C", "two"},
        {{}, 2, "A", {}}, {1, 7, "B", "one"}, {{}, 1, "A", {}},
        {2, 6, "C", "two"}, {1, 3, "B", "two"}, {2, 9, "O'Neil; --", "one"}
    };
    require(refql::insert_many(db, rows, refql::without_keys));

    // Every possible boundary, including the last member of a NULL or tied run.
    auto verify = [&](const auto& pages, const auto& reference) {
        auto expected = require(refql::execute(db, reference));
        CHECK(require(refql::execute(db, pages)) == expected);
        for (std::size_t i = 0; i < expected.size(); ++i) {
            auto last = expected[i];
            auto next = pages.after(last);
            last = {};
            auto suffix = require(refql::execute(db, next));
            CHECK(std::ranges::equal(suffix, std::span(expected).subspan(i + 1)));
            auto limited = require(refql::execute(db, next.limit(3)));
            CHECK(std::ranges::equal(limited, suffix | std::views::take(3)));
        }
        auto page = pages.limit(2);
        auto collected = require(refql::execute(db, page));
        while (!collected.empty()) {
            auto more = require(refql::execute(db, page.after(collected.back())));
            if (more.empty())
                break;
            collected.append_range(more);
            CHECK(collected.size() <= expected.size());
        }
        CHECK(collected == expected);
    };

    require(refql::create_table<triple>(db));
    const triple groups[] = {{2, "A", 4}, {1, "B", 3}, {1, "A", 2}, {1, "A", 1}};
    require(refql::insert_many(db, groups, refql::without_keys));
    auto three = refql::select<triple>().order_by(refql::field<^^triple::region>.ascending(),
                                                  refql::field<^^triple::label>.ascending());
    auto all = three.order_by(refql::field<^^triple::id>.ascending());
    verify(three.keyset(), all);
    verify(require(three.dynamic().keyset()), all);

    auto base = refql::select<ticket>();
    verify(base.keyset(), base.order_by(id.ascending()));
    verify(require(refql::dynamic_select<ticket>().keyset()), base.order_by(id.ascending()));
    auto scoped = refql::select(source).order_by(source.column<^^ticket::priority>().descending());
    verify(scoped.keyset(), scoped.order_by(source.column<^^ticket::id>().ascending()));
    auto typed = base.order_by(name.descending(), id.ascending());
    verify(typed.keyset(), typed);
    auto inverse = base.order_by(priority.ascending(), id.descending());
    verify(inverse.keyset(), inverse);
    auto ranked = base.where(id > 1 || name == "A").order_by(priority.descending()).keyset().limit(4);
    auto seek = ranked.after(rows[0]);
    auto boundary = seek.description().predicate[3];
    CHECK(boundary.operation == refql::expression_op::after_ranges);
    CHECK(boundary.operand_index == 3 && boundary.operand_count == 2 && !boundary.nulls);
    auto at_null = ranked.after(rows[3]);
    auto null_node = at_null.description().predicate[3];
    CHECK(null_node.nulls == 1 && null_node.operand_count == 1);
    CHECK(require(refql::execute(db, at_null.project(id))) == std::vector<int>{5});
    auto ranked_plan = require(refql::prepare_select(db, seek));
    CHECK(!ranked_plan.execute(at_null));
    auto rebound = ranked.after(rows[6]);
    CHECK(require(ranked_plan.execute(rebound)) == require(refql::execute(db, rebound)));
    auto hidden = seek.project(name);
    auto names = require(refql::execute(db, hidden));
    CHECK((names == std::vector<std::string>{"O'Neil; --", "B", "B", "A"}));
    auto reader = require(refql::stream(db, hidden));
    CHECK(require(reader.next()) == names.front());
    require(reader.close());
    std::vector<std::string> seen;
    require(refql::for_each_view(db, hidden, [&](std::string_view value) { seen.emplace_back(value); }));
    CHECK(seen == names);
    auto label = require(refql::dynamic_field<ticket>::resolve("display name"));
    auto runtime_names = require(refql::execute(db, require(seek.project(label))));
    CHECK(runtime_names.size() == names.size());
    for (std::size_t i = 0; i < names.size(); ++i)
        CHECK(require(runtime_names[i].get(name)) == names[i]);
    CHECK(require(refql::execute(db, seek.limit(0))).empty());
    auto forward = base.where(id > 1 || name == "A").order_by(name.ascending());
    auto pages = forward.keyset();
    auto ordered = forward.order_by(id.ascending());
    verify(pages, ordered);
    auto backwards = base.order_by(name.descending(), id.descending());
    verify(backwards.keyset(), backwards);
    auto runtime = refql::dynamic_select<ticket>();
    auto selected_name = require(runtime.resolve("display name"));
    runtime.where(id.in({1, 2, 3, 5, 6, 8, 9})).order_by(selected_name.ascending());
    auto boundaries = require(runtime.keyset());
    verify(boundaries, runtime.order_by(id.ascending()));
    verify(require(backwards.dynamic().keyset()), backwards);

    // Prior filters, two ordered values (one copy each), then LIMIT.
    auto sample = pages.after(rows[0]).limit(3);
    auto nodes = sample.description().predicate;
    CHECK(nodes.size() == 5 && nodes[3].operation == refql::expression_op::after_order);
    CHECK(nodes[3].operand_index == 3 && nodes[3].operand_count == 2);
    auto typed_plan = require(refql::prepare_select(db, sample));
    auto another = pages.after(rows[5]).limit(4);
    CHECK(require(typed_plan.execute(another)) == require(refql::execute(db, another)));
    auto dynamic_sample = boundaries.after(rows[5]);
    auto runtime_nodes = dynamic_sample.description().predicate;
    CHECK(runtime_nodes[1].operation == refql::expression_op::after_order);
    CHECK(runtime_nodes[1].operand_index == 8 && runtime_nodes[1].operand_count == 2);
    auto dynamic_plan = require(refql::prepare_select(db, dynamic_sample));
    CHECK(require(dynamic_plan.execute(boundaries.after(rows[4]))) ==
          require(refql::execute(db, boundaries.after(rows[4]))));
    auto projected = pages.after(rows[5]).limit(2).project(id);
    auto stream = require(refql::stream(db, projected));
    CHECK(require(stream.next()) == 2);
    require(stream.close());

    auto different_order = require(refql::dynamic_select<ticket>()
        .where(id.in({1, 2, 3, 5, 6, 8, 9})).order_by(name.descending()).keyset());
    CHECK(!dynamic_plan.execute(different_order.after(rows[4])));

    auto reverse = base.order_by(id.descending());
    verify(reverse.keyset(), reverse);
    auto mixed = base.where(id > 1).order_by(priority.ascending(), team.descending(), name.ascending());
    verify(mixed.keyset(), mixed.order_by(id.ascending()));
    auto descending = base.order_by(priority.descending(), team.ascending(), id.descending());
    verify(descending.keyset(), descending);
    auto dyn = refql::dynamic_select<ticket>();
    auto selected = require(dyn.resolve("team"));
    dyn.where(id.in({1, 2, 3, 5, 6, 8, 9})).order_by(selected.descending(), priority.ascending());
    auto dynamic_pages = require(dyn.keyset());
    verify(dynamic_pages, dyn.order_by(id.ascending()));
    auto runtime_plan = require(refql::prepare_select(db, dynamic_pages.after(rows[7]).limit(3)));
    CHECK(require(runtime_plan.execute(dynamic_pages.after(rows[2]).limit(3))) ==
          require(refql::execute(db, dynamic_pages.after(rows[2]).limit(3))));
    CHECK(!refql::dynamic_select<ticket>().offset(0).keyset());
    CHECK(!base.order_by(id.ascending()).dynamic().order_by(name.descending()).keyset());
    CHECK(!refql::dynamic_select<ticket>().order_by(selected.ascending(), selected.descending()).keyset());

    auto page = base.where(id > 0).limit(2).keyset();
    auto next = page.after(rows[5]);
    auto plan = require(refql::prepare_select(db, next));
    CHECK(require(plan.execute(next)).front().id == 2);
    CHECK(require(plan.execute(page.after(rows[7]))).front().id == 4);
    CHECK(require(plan.execute(page.after(rows[8]))).empty());
    CHECK(!refql::execute(db, page.limit(-1)));
    CHECK(require(refql::execute(db, page.limit(0))).empty());
    auto cursor = require(refql::stream(db, next.project(id)));
    CHECK(require(cursor.next()) == 2);
    require(cursor.close());
    auto nullable = base.order_by(team.ascending()).keyset();
    auto prepared = require(refql::prepare_select(db, nullable.after(rows[0])));
    CHECK(!prepared.execute(nullable.after(rows[1])));
    CHECK(!require(prepared.execute(nullable.after(rows[0]))).empty());
    require(tx.rollback());
}

} // namespace keyset_tests

#endif // REFQL_TEST_KEYSET_H
