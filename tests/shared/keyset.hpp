#pragma once

#include <refql/crud.hpp>
#include <refql/query.hpp>
#include <refql/tag.hpp>

namespace keyset_tests {

struct ticket
{
    std::optional<int> priority;
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"display name"}]] std::string name;
    std::optional<std::string> team;
    bool operator==(const ticket&) const = default;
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

    auto base = refql::select<ticket>();
    verify(base.keyset(), base.order_by(id.ascending()));
    verify(require(refql::dynamic_select<ticket>().keyset()), base.order_by(id.ascending()));
    auto scoped = refql::select(source).order_by(source.column<^^ticket::priority>().descending());
    verify(scoped.keyset(), scoped.order_by(source.column<^^ticket::id>().ascending()));
    auto typed = base.order_by(name.descending(), id.ascending());
    verify(typed.keyset(), typed);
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
    auto runtime_plan = require(refql::prepare_select(db, dynamic_pages.after(rows[7])));
    CHECK(require(runtime_plan.execute(dynamic_pages.after(rows[2]))) ==
          require(refql::execute(db, dynamic_pages.after(rows[2]))));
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
