#include "check.hpp"

#include <refql/crud.hpp>
#include <refql/query.hpp>

#include <limits>

namespace {

using test::require;
using namespace std::chrono_literals;
using refql::postgres::active_wait;
using refql::postgres::chunked;
using refql::postgres::connection;

struct chunk_item
{
    [[=refql::primary_key{}]] int id;
    std::optional<std::string> label;
    std::vector<std::byte> bytes;
    bool operator==(const chunk_item&) const = default;
};

constexpr auto id = refql::field<^^chunk_item::id>;
constexpr auto label = refql::field<^^chunk_item::label>;
using view = refql::view_t<chunk_item>;

template<class P>
concept accepts = requires(connection& db, P options) {
    refql::stream(db, refql::select<chunk_item>(), options);
    refql::for_each_view(db, refql::select<chunk_item>(), [](const view&) {}, options);
};

static_assert(accepts<chunked> && accepts<refql::policy_set<chunked>>);
static_assert(!accepts<refql::postgres::pipelined>);
static_assert(!accepts<refql::batch_size>);
static_assert(!accepts<decltype(chunked{} | refql::batch_size{})>);

using wait_options = decltype(chunked{} | active_wait{12us});
static_assert(accepts<wait_options> && accepts<decltype(active_wait{} | chunked{})>);
static_assert(!accepts<active_wait> && !accepts<refql::policy_set<active_wait>>);
static_assert(!accepts<decltype(active_wait{} | refql::batch_size{})>);
static_assert(!accepts<decltype(chunked{} | active_wait{} | refql::batch_size{})>);
static_assert(active_wait{}.budget == 12us);

void raw_rows(connection& db)
{
    auto stmt = require(db.prepare("SELECT generate_series(1,35)"));
    auto write = [](auto&) -> refql::result<void> { return {}; };
    auto cursor = require(open_select(stmt, {{}, write}, chunked{16}));
    auto first = require(next_row(cursor)).value();
    refql::detail::record_source source;
    CHECK(change_record_source(first, source));
    auto moved = std::move(cursor);
    CHECK(require(first.column_count()) == 1);
    auto second = require(next_row(moved)).value();
    CHECK(!change_record_source(second, source));
    CHECK(!first.column_count() && !first.value(0, 23) && !first.column_type(0));
    CHECK(require(second.value(0, 23)).size() == 4);
    for (int i = 3; i <= 16; ++i)
        CHECK(require(next_row(moved)));
    auto next = require(next_row(moved)).value();
    CHECK(change_record_source(next, source));
    CHECK(!second.is_null(0) && !first.column_name(0));
    CHECK(require(next.column_count()) == 1);
    require(close_cursor(moved));
    CHECK(!next.column_count() && !first.column_count());
    CHECK(stmt.execute());
}

void traversal(connection& db)
{
    auto tx = require(db.begin_transaction());
    require(refql::create_table<chunk_item>(db));
    require(db.execute("INSERT INTO public.chunk_item SELECT i, CASE WHEN i%2=0 THEN repeat('x', i) END,"
                       " decode('00ff', 'hex') FROM generate_series(1,35) i"));
    auto base = refql::select<chunk_item>().order_by(id.ascending());
    auto q = base.dynamic().where(id > 0);
    auto expected = require(refql::execute(db, q));
    auto plan = require(refql::prepare_select(db, q));
    CHECK(!plan.stream(base.dynamic(), chunked{}));
    CHECK(!refql::stream(db, q, chunked{0}));
    CHECK(!plan.stream(q, chunked{std::size_t(std::numeric_limits<int>::max()) + 1}));
    CHECK(!refql::for_each_view(db, q, [](const view&) { CHECK(false); }, chunked{0}));
    auto empty = require(refql::stream(db, base.limit(0), chunked{}));
    CHECK(!require(empty.next()));

    for (std::size_t size : {1, 2, 16, 35, 64}) {
        chunked options{size};
        auto rows = require(plan.stream(q, options));
        CHECK(!db.execute("SELECT 1") && !plan.stream(q) && !tx.commit());
        auto first = require(rows.next());
        auto moved = std::move(rows);
        std::size_t count = 1;
        for (auto& row : moved) {
            CHECK(row && *row == expected.at(count++));
            if (count == 3)
                break;
        }
        while (auto row = require(moved.next()))
            CHECK(*row == expected.at(count++));
        CHECK(count == expected.size() && *first == expected.front());
        std::vector<chunk_item> copies;
        require(refql::for_each_view(db, q, [&](const view& row) {
            copies.push_back(refql::own(row));
        }, options));
        CHECK(copies == expected);
    }
    auto nullable = require(refql::stream(db, base.project(label), refql::policy_set{chunked{2}}));
    auto null = require(nullable.next());
    CHECK(null && !*null && **require(nullable.next()) == "xx");
    require(nullable.close());
    require(nullable.close());
    auto field = require(base.resolve("id"));
    auto dynamic = require(refql::stream(db, require(base.project(field)), chunked{2}));
    CHECK(require(require(dynamic.next())->get(id)) == 1);
    require(dynamic.close());

    int calls = 0;
    require(plan.for_each_view(base.dynamic().where(id > 3), [&](const view& row) {
        CHECK(row.id == 4 && !plan.execute(q));
        ++calls;
        return false;
    }, chunked{8}));
    CHECK(calls == 1);
    auto failed = plan.for_each_view(q, [](const view&) -> refql::result<bool> {
        return refql::unexpected(refql::error{42, 42, "stop", "visitor"});
    }, chunked{8});
    CHECK(!failed && failed.error().code == 42);
    try {
        require(plan.for_each_view(q, [](const view&) { throw 7; }, chunked{8}));
        CHECK(false);
    } catch (int value) {
        CHECK(value == 7);
    }
    CHECK(require(plan.execute(q)) == expected);
    require(tx.rollback());
}

void waiting(connection& db)
{
    auto tx = require(db.begin_transaction());
    require(refql::create_table<chunk_item>(db));
    require(db.execute("INSERT INTO public.chunk_item SELECT i, 'test', repeat('a',8192)::bytea "
                       "FROM generate_series(1,39) i"));
    auto q = refql::select<chunk_item>().order_by(id.ascending());
    auto plan = require(refql::prepare_select(db, q));
    CHECK(!refql::stream(db, q, chunked{} | active_wait{-1us}));
    CHECK(!plan.stream(q, active_wait{} | chunked{1}));
    CHECK(!plan.for_each_view(q, [](const view&) { CHECK(false); }, active_wait{-1us} | chunked{2}));
    auto expected = require(plan.execute(q));
    for (auto wait : {0us, 1us, 12us, 32us}) {
        auto rows = require(plan.stream(q, chunked{3} | active_wait{wait}));
        auto first = require(rows.next());
        auto moved = std::move(rows);
        CHECK(!plan.execute(q));
        std::size_t n = 1;
        while (auto row = require(moved.next()))
            CHECK(*row == expected.at(n++));
        CHECK(n == expected.size() && *first == expected.front());

        n = 0;
        require(refql::for_each_view(db, q, [&](const view& row) {
            CHECK(refql::own(row) == expected.at(n++));
        }, active_wait{wait} | chunked{4}));
        CHECK(n == expected.size());
    }

    int seen = 0;
    require(plan.for_each_view(q, [&](const view&) { return ++seen < 5; }, chunked{2} | active_wait{}));
    CHECK(seen == 5 && require(plan.execute(q)) == expected);
    auto single = require(plan.stream(q, chunked{1} | active_wait{0us}));
    CHECK(require(single.next()) == expected.front());
    require(single.close());

    // The third row is delayed beyond the budget. A timeout of the active
    // phase must fall back to blocking, without losing the next result.
    auto stmt = require(db.prepare("SELECT i, repeat('x', 16384), "
                                   "CASE WHEN i = 3 THEN pg_sleep(0.01) END FROM generate_series(1,5) i"));
    auto write = [](auto&) -> refql::result<void> { return {}; };
    auto cursor = require(open_select(stmt, {{}, write}, chunked{2} | active_wait{1us}));
    for (int i = 1; i <= 5; ++i) {
        auto row = require(next_row(cursor));
        CHECK(row && require(refql::postgres::read_value<int>(*row, 0)) == i);
    }
    CHECK(!require(next_row(cursor)));
    require(tx.rollback());
}

struct chunk_failure { int value; };
struct chunk_overflow { std::uint8_t value; };

void failures(connection& db, auto options)
{
    auto tx = require(db.begin_transaction());
    require(db.execute("CREATE VIEW public.chunk_overflow AS SELECT i::smallint AS value "
                       "FROM generate_series(254,270) i"));
    auto bad = require(refql::stream(db, refql::select<chunk_overflow>(), options));
    CHECK(require(bad.next())->value == 254 && require(bad.next())->value == 255);
    CHECK(!bad.next() && !require(bad.next()));

    require(db.execute("CREATE VIEW public.chunk_failure AS SELECT 1/(i-70) AS value "
                       "FROM generate_series(1,100) i"));
    auto q = refql::select<chunk_failure>();
    require(db.execute("SAVEPOINT before_error"));
    auto rows = require(refql::stream(db, q, options));
    int seen = 0;
    bool server_error = false;
    for (auto& row : rows) {
        if (!row) {
            CHECK(row.error().sqlstate == "22012");
            server_error = true;
            break;
        }
        ++seen;
    }
    CHECK(server_error && seen > 0 && seen <= 69 && !require(rows.next()));
    require(db.execute("ROLLBACK TO before_error"));
    auto early = require(refql::stream(db, q, options));
    CHECK(require(early.next()));
    auto closed = early.close();
    CHECK(!closed && closed.error().sqlstate == "22012");
    require(db.execute("ROLLBACK TO before_error"));
    auto failed = refql::for_each_view(db, q, [](const auto&) -> refql::result<void> {
        return refql::unexpected(refql::error{42, 42, "first", "visitor"});
    }, options);
    CHECK(!failed && failed.error().code == 42);
    require(tx.rollback());
}

} // namespace

int main()
{
    auto db = test::open();
    raw_rows(db);
    traversal(db);
    waiting(db);
    failures(db, chunked{16});
    failures(db, chunked{16} | active_wait{});
    auto detached = [] {
        auto local = test::open();
        auto tx = require(local.begin_transaction());
        require(refql::create_table<chunk_item>(local));
        require(local.execute("INSERT INTO public.chunk_item VALUES (1,NULL,'')"));
        auto q = refql::select<chunk_item>();
        auto plan = require(refql::prepare_select(local, q));
        return require(plan.stream(q, chunked{4}));
    }();
    CHECK(require(detached.next())->id == 1);
    require(detached.close());
}
