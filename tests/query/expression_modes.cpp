#ifdef DB_sqlite
#include "../sqlite/check.hpp"
#include <refql/sqlite/pmr.hpp>
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
#include <refql/postgres/pmr.hpp>
namespace driver = refql::postgres;
#endif
#include <refql/pmr.hpp>
#include <refql/async/mapping.hpp>

namespace {
using test::require;
namespace ra = refql::async;

struct m25_line
{
    [[=refql::primary_key{}]] int id;
    std::string label;
    int units;
    std::optional<int> price;
};
constexpr auto id = refql::field<^^m25_line::id>;
constexpr auto label = refql::field<^^m25_line::label>;
constexpr auto units = refql::field<^^m25_line::units>;
constexpr auto price = refql::field<^^m25_line::price>;

using record = std::tuple<int, std::string, std::optional<int>, std::optional<std::int64_t>>;
using records = std::vector<record>;

auto report(auto q, auto quantity, auto text, int extra, std::string_view suffix)
{
    auto total = (quantity + extra) * price;
    auto caption = refql::concat(refql::upper(refql::trim(text)), suffix);
    auto frame = refql::window().order_by(id.ascending()).rows_between(refql::preceding(1), refql::current_row);
    auto running = refql::sum(total).filter(quantity > 0).over(frame);
    return q.where(refql::coalesce(total, 0) >= 0).order_by(id.ascending())
        .project(id, caption, total, running);
}

auto dynamic_report(int extra, std::string suffix, std::string_view column = "units")
{
    auto q = refql::dynamic_select<m25_line>();
    return report(q, require(q.resolve_as<int>(column)), require(q.resolve_as<std::string>("label")),
                  extra, suffix);
}

records reference(driver::connection& db)
{
    require(db.execute(R"(CREATE VIEW m25_reference AS
        SELECT id, upper(trim(label)) || '!' AS caption, (units + 2) * price AS total,
        sum((units + 2) * price) FILTER (WHERE units > 0)
          OVER (ORDER BY id ROWS BETWEEN 1 PRECEDING AND CURRENT ROW) AS running
        FROM m25_line WHERE coalesce((units + 2) * price, 0) >= 0)"));
    struct m25_reference {
        int id;
        std::string caption;
        std::optional<int> total;
        std::optional<std::int64_t> running;
    };
    constexpr auto key = refql::field<^^m25_reference::id>;
    auto query = refql::select<m25_reference>().order_by(key.ascending())
        .project(key, refql::field<^^m25_reference::caption>, refql::field<^^m25_reference::total>,
                 refql::field<^^m25_reference::running>);
    auto rows = require(refql::execute(db, query));
    CHECK((rows == records{{1, "APPLE!", 20, 20}, {2, "PEAR!", {}, 20}, {3, "PLUM!", 6, {}}}));
    return rows;
}

void modes(driver::connection& db, const auto& q, const records& expected)
{
    static_assert(std::same_as<typename std::remove_cvref_t<decltype(q)>::row_type, record>);
    CHECK(require(refql::execute(db, q)) == expected);
    CHECK(require(refql::first(db, q)) == expected.front());
    CHECK(!refql::one(db, q));
    CHECK(require(refql::exists(db, q)));

    auto plan = require(refql::prepare_select(db, q));
    records retained;
    require(plan.for_each_view(q, [&](const auto& view) {
        retained.push_back(refql::own(view));
        return retained.size() < 2;
    }));
    CHECK(retained.size() == 2 && retained.back() == expected[1]);
    CHECK(require(plan.execute(q)) == expected);
    {
        auto cursor = require(refql::stream(db, q));
        for (const auto& value : expected) CHECK(require(cursor.next()) == value);
        CHECK(!require(cursor.next()));
    }

    std::pmr::monotonic_buffer_resource arena;
    refql::pmr::memory_resource memory{arena, expected.size()};
    auto rows = require(plan.execute(q, memory));
    CHECK(rows.get_allocator().resource() == &arena && rows.size() == expected.size());
    auto cursor = require(plan.stream(q, memory));
    for (const auto& value : expected) {
        auto row = require(cursor.next());
        CHECK(row && std::get<1>(*row).get_allocator().resource() == &arena);
        CHECK(std::string_view(std::get<1>(*row)) == std::get<1>(value));
        CHECK(std::get<2>(*row) == std::get<2>(value) && std::get<3>(*row) == std::get<3>(value));
    }
    CHECK(!require(cursor.next()));
}

void recovery(driver::connection& db)
{
    auto tx = require(db.begin_transaction());
    auto change = [](int divisor) {
        return refql::update<m25_line>().set(units, (units + 4) / divisor)
            .where(id == 1).returning(units * 2);
    };
    auto plan = require(refql::prepare_update(db, change(1)));
    auto mark = require(tx.make_savepoint());
    CHECK(!plan.execute(change(0)));
    require(mark.rollback());
    require(mark.commit());
    CHECK(require(plan.execute(change(2))) == std::vector{6});
    require(tx.rollback());
    CHECK(require(refql::one(db, refql::select<m25_line>().where(id == 1).project(units))) == 3);
}
} // namespace

int main()
{
#ifdef DB_sqlite
    auto factory = driver::connection_factory{":memory:"};
#else
    auto info = std::getenv("REFQL_TEST_POSTGRES");
    if (!info || !*info) return 77;
    auto factory = driver::connection_factory{info};
#endif
    std::pmr::synchronized_pool_resource arena;
    refql::pmr::memory_resource memory{arena};
    auto workers = require(ra::make_pool(factory));
    auto expected = require(workers.submit([](driver::connection& db) -> refql::result<records> {
        require(refql::create_table<m25_line>(db));
        require(db.execute("INSERT INTO m25_line VALUES "
            "(1, ' Apple ', 3, 4), (2, 'Pear', 2, NULL), (3, 'Plum', 0, 3), (4, 'Excluded', -3, 5)"));
        auto rows = reference(db);
        modes(db, report(refql::select<m25_line>(), units, label, 2, "!"), rows);
        modes(db, dynamic_report(2, "!"), rows);
        recovery(db);
        return rows;
    }).get());

    auto q = dynamic_report(2, "!");
    auto pending = ra::execute(workers, q);
    q = dynamic_report(0, "?");
    CHECK(require(pending.get()) == expected);
    auto plan = require(ra::prepare_select(workers, q).get());
    CHECK(!plan.execute(dynamic_report(2, "!", "id")).get());
    CHECK(require(plan.execute(dynamic_report(2, "!")).get()) == expected);
    {
#ifdef DB_postgres
        auto rows = ra::stream(plan, dynamic_report(2, "!"), {.capacity = 1}, memory, driver::chunked{2});
#else
        auto rows = ra::stream(plan, dynamic_report(2, "!"), {.capacity = 1}, memory);
#endif
        for (const auto& value : expected) {
            auto row = require(rows.next().get());
            CHECK(row && std::get<1>(*row).get_allocator().resource() == &arena);
            CHECK(std::string_view(std::get<1>(*row)) == std::get<1>(value));
            CHECK(std::get<3>(*row) == std::get<3>(value));
        }
        CHECK(!require(rows.next().get()));
    }

    auto base = refql::dynamic_select<m25_line>();
    auto n = require(base.resolve_as<int>("units"));
    base.where((n + 1) > 1).order_by((n * 2).ascending());
    auto columns = require(base.project(require(base.resolve("id"))));
    auto batch = require(ra::execute_batch(workers, columns, memory).get());
    CHECK(batch.size() == 2 && require(batch[0].get(id)) == 2 && require(batch[1].get(id)) == 1);

    auto add = [](int key, std::string_view suffix) {
        return refql::insert(m25_line{key, "Added", 4, 8}).returning(refql::concat(label, suffix));
    };
    auto insert = require(ra::prepare_insert(workers, add(1, "?")).get());
    auto added = require(insert.execute(add(5, "!"), memory).get());
    CHECK(added.size() == 1 && added.front() == "Added!" && added.front().get_allocator().resource() == &arena);
    auto edit = refql::dynamic_update<m25_line>().set(units, (n + 2) * 3)
        .where(id == 5).returning(units + 1);
    auto update = require(ra::prepare_update(workers, edit).get());
    CHECK(require(update.execute(edit).get()) == std::vector{19});
    auto merge = [](int n) {
        return refql::upsert(m25_line{5, "incoming", n, 0})
            .set(units, units + refql::excluded(units)).where(refql::excluded(units) > 0)
            .returning(units);
    };
    auto upsert = require(ra::prepare_insert(workers, merge(0)).get());
    CHECK(require(upsert.execute(merge(3)).get()) == std::vector{21});
    CHECK(require(ra::execute(workers, merge(-1)).get()).empty());
    auto del = refql::erase<m25_line>().where(id == 5).returning(refql::upper(label));
    CHECK(require(ra::execute(workers, del, memory).get()).front() == "ADDED");
    require(workers.submit([](auto& db) {
        require(db.execute("DROP VIEW m25_reference"));
        return db.execute("DROP TABLE m25_line");
    }).get());
}
