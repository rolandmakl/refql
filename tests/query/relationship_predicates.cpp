#ifdef DB_sqlite
#include "../sqlite/check.hpp"
#include <refql/sqlite/pmr.hpp>
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
#include <refql/postgres/pmr.hpp>
namespace driver = refql::postgres;
#endif
#include <refql/relationships.hpp>
#include <refql/async/mapping.hpp>
using test::require;

namespace {
struct book { [[=refql::primary_key{}]] int id; std::string title; };
struct author { [[=refql::primary_key{}]] int id; std::string name; };
struct credit {
    [[=refql::foreign_key{^^book::id}]] int book_id;
    [[=refql::foreign_key{^^author::id}]] int author_id;
    int position;
};
struct prize {
    [[=refql::foreign_key{^^author::id}]] int writer;
    int year;
};
struct rank_value { int value; };
int relationship_operand(rank_value rank) { return rank.value; }
struct implicit_rank { int value; operator int() const { return value; } };
template<class Rank>
struct [[=refql::table{"credit"}]] ranked_credit {
    [[=refql::foreign_key{^^book::id}]] int book_id;
    Rank position;
};
struct summary { std::string title; std::int64_t n; };
constexpr auto authors = refql::through<^^credit::book_id, ^^credit::author_id>;
constexpr auto credits = refql::to_many(refql::relationship_of<^^credit::book_id>);
constexpr auto prizes = refql::to_many(refql::relationship_of<^^prize::writer>);
constexpr auto id = refql::field<^^book::id>;
constexpr auto title = refql::field<^^book::title>;
constexpr auto name = refql::field<^^author::name>;
constexpr auto position = refql::field<^^credit::position>;
constexpr auto year = refql::field<^^prize::year>;

void seed(driver::connection& db)
{
    require(refql::create_table<book>(db));
    require(refql::create_table<author>(db));
    require(refql::create_table<credit>(db));
    require(refql::create_table<prize>(db));
    require(db.execute("INSERT INTO book VALUES (1,'one'),(2,'two'),(3,'three'),(4,'four')"));
    require(db.execute("INSERT INTO author VALUES (1,'A'),(2,'B'),(3,'C')"));
    require(db.execute("INSERT INTO credit VALUES (1,1,1),(1,2,2),(2,2,1),(2,2,2),(3,3,1)"));
    require(db.execute("INSERT INTO prize VALUES (1,2010),(2,2020),(2,2021)"));
}

void predicates(driver::connection& db)
{
    auto books = refql::select<book>().order_by(id.ascending());
    auto keys = [&](auto q) { return require(refql::execute(db, q.project(id))); };
    constexpr auto ranks = refql::to_many(refql::relationship_of<^^ranked_credit<rank_value>::book_id>);
    constexpr auto implicit = refql::to_many(refql::relationship_of<^^ranked_credit<implicit_rank>::book_id>);
    CHECK(keys(books.where_has(ranks.where(refql::field<^^ranked_credit<rank_value>::position> == rank_value{2})))
          == (std::vector{1,2}));
    CHECK(!refql::execute(db, books.where_has(implicit.where(
        refql::field<^^ranked_credit<implicit_rank>::position> == implicit_rank{2}))));
    CHECK(keys(books.where_missing(authors)) == std::vector<int>{4});
    CHECK(keys(books.where_has(refql::through<^^credit>)) == (std::vector{1,2,3}));
    CHECK(keys(books.where_has(authors.where(name == "B").where(position == 1))) == std::vector<int>{2});
    CHECK(keys(books.where_missing(credits.where(position >= 2))) == (std::vector{3,4}));
    CHECK(keys(books.where(refql::related_count(authors.where(name == "B")) == 2)) == std::vector<int>{2});
    CHECK(keys(books.where(refql::related_count(authors) != 2)) == (std::vector{3,4}));
    CHECK(keys(books.where(refql::related_count(credits) < 1)) == std::vector<int>{4});
    CHECK(keys(books.where(refql::related_count(credits) <= 1)) == (std::vector{3,4}));
    CHECK(keys(books.where(refql::related_count(credits) > 1)) == (std::vector{1,2}));
    auto nested = authors.where_has(prizes.where(year >= 2020)).where(name != "A");
    CHECK(keys(books.where(id > 0).where_has(nested).where(id < 2)) == std::vector<int>{1});
    auto expression = (refql::has(nested) && !(id == 2)) || refql::missing(authors);
    CHECK(keys(books.where(expression)) == (std::vector{1,4}));
    auto both = books.where_has(authors.where(name == "A")).include(authors);
    auto included = require(refql::execute(db, both));
    CHECK(included.size() == 1 && std::get<1>(included[0]).size() == 2);
    CHECK(!refql::execute(db, books.where_has(authors.dynamic().limit(1))));
    CHECK(!refql::execute(db, books.where_has(authors.dynamic().order_by(name.ascending()))));
    CHECK(!refql::execute(db, books.where(refql::related_count(authors) > UINT64_MAX)));
}

void counts(driver::connection& db)
{
    auto selected = refql::related_count(authors.where(name == "B"));
    auto ranked = refql::select<book>().where(id >= 1)
        .order_by(selected.descending(), id.ascending()).limit(4);
    auto q = ranked.project(title, refql::related_count(authors), selected);
    using row = std::tuple<std::string, std::int64_t, std::int64_t>;
    const std::vector<row> expected{{"two",2,2},{"one",2,1},{"three",1,0},{"four",0,0}};
    // Independent grouped SQL reference, including the book with no credits.
    require(db.execute("CREATE VIEW expected_counts AS SELECT b.id AS id,b.title AS title,"
        " COUNT(a.id) AS total, COUNT(CASE WHEN a.name='B' THEN 1 END) AS selected_count"
        " FROM book b LEFT JOIN credit c ON b.id=c.book_id LEFT JOIN author a ON a.id=c.author_id"
        " GROUP BY b.id,b.title"));
    struct expected_counts { int id; std::string title; std::int64_t total; std::int64_t selected_count; };
    constexpr auto matching = refql::field<^^expected_counts::selected_count>;
    auto reference = refql::select<expected_counts>()
        .order_by(matching.descending(), refql::field<^^expected_counts::id>.ascending())
        .project(refql::field<^^expected_counts::title>, refql::field<^^expected_counts::total>, matching);
    CHECK(require(refql::execute(db, reference)) == expected);
    auto prepared = require(refql::prepare_select(db, q));
    CHECK(require(prepared.execute(q)) == expected);
    auto cursor = require(prepared.stream(q));
    for (const auto& value : expected)
        CHECK(*require(cursor.next()) == value);
    CHECK(!require(cursor.next()));
    int seen = 0;
    require(refql::for_each_view(db, q, [&](const auto& tuple) {
        CHECK(refql::own(tuple) == expected[seen++]);
    }));
    CHECK(seen == 4);
    auto named = ranked.project<summary>(refql::into<^^summary::n>(selected), refql::into<^^summary::title>(title));
    std::pmr::monotonic_buffer_resource arena;
    refql::pmr::memory_resource memory{arena};
    auto values = require(refql::execute(db, named, memory));
    CHECK(values.front().title == "two" && values.front().n == 2);
    CHECK(values.front().title.get_allocator().resource() == &arena);
    auto field = require(ranked.resolve("title"));
    auto dynamic = require(ranked.project(std::array{field}, selected));
    auto rows = require(refql::execute(db, dynamic, memory));
    CHECK(require(std::get<0>(rows.front()).get_ref(title)).get() == "two" && std::get<1>(rows.front()) == 2);
    auto graph = ranked.project(selected).include(authors);
    auto pages = require(refql::stream(db, graph, memory, refql::relationship_page{1}));
    auto page = require(pages.next());
    CHECK(std::get<0>(*page) == 2 && std::get<1>(*page).size() == 2);
    require(pages.close());
    auto best = authors.where(position > 0).order_by(refql::related_count(prizes.where(year > 2018)).descending())
        .limit(1).project(name);
    auto linked = require(refql::execute(db, refql::select<book>().where(id == 1).include(best)));
    CHECK(std::get<1>(linked[0]) == std::vector<std::string>{"B"});
}

void runtime(driver::connection& db)
{
    auto incoming = require(refql::resolve_relationship<credit, book>("book_id"));
    auto outgoing = require(refql::resolve_relationship<credit, author>("author_id"));
    auto path = require(refql::through_keys(incoming, outgoing));
    auto selected = require(path.resolve(refql::source<author>, "name"));
    auto build = [&](std::string value, bool multiple) {
        auto filter = path.where(require(selected.equal(value)));
        auto q = refql::dynamic_select<book>();
        q.where(id >= 1);
        q.where_has(filter);
        if (multiple)
            q.where(refql::related_count(filter) >= 2);
        q.where(id.in(std::vector{1,2,3}));
        q.order_by(id.ascending());
        return q.project(id, refql::related_count(filter));
    };
    auto plan = require(refql::prepare_select(db, build("A", false)));
    auto data = require(plan.execute(build("B", false)));
    CHECK(data.size() == 2 && std::get<1>(data[1]) == 2);
    CHECK(!plan.execute(build("B", true)));
    CHECK(require(refql::execute(db, build("B", true))).size() == 1);
    CHECK(require(plan.execute(build("' OR 1=1 --", false))).empty());
    auto nested = [](std::vector<int> years, std::uint64_t threshold) {
        auto writers = authors.where_has(prizes.where(year.in(std::move(years)))).dynamic();
        return refql::select<book>().where(refql::related_count(writers) >= threshold)
            .order_by(id.ascending()).project(id);
    };
    auto counts = require(refql::prepare_select(db, nested({2010}, 1)));
    CHECK(require(counts.execute(nested({2020}, 2))) == std::vector<int>{2});
    CHECK(!counts.execute(nested({2020,2021}, 2)));
    CHECK(!counts.execute(nested({2020}, UINT64_MAX)));
    auto single = refql::select<book>().project(refql::related_count(authors.where(name == "A")));
    auto scalar = require(refql::prepare_select(db, single));
    CHECK(!scalar.execute(refql::select<book>().project(refql::related_count(authors.where(position == 1)))));
}

void mutations(driver::connection& db)
{
    auto rename = [](std::string who) {
        return refql::update<book>().set(title, "new").where_has(authors.where(name == who)).where(id <= 2);
    };
    auto plan = require(refql::prepare_update(db, rename("A")));
    CHECK(require(plan.execute(rename("B"))) == 2);
    auto changed = refql::update<book>().set(title, "new").where_has(authors.where(position > 0)).where(id <= 2);
    CHECK(!plan.execute(changed));
    auto remove = refql::dynamic_erase<book>();
    remove.where_missing(authors);
    auto ids = require(refql::execute(db, remove.returning(id)));
    CHECK(ids == std::vector<int>{4});
}
} // namespace

int main()
{
#ifdef DB_sqlite
    auto db = require(driver::connection::open(":memory:"));
#else
    auto db = test::open();
#endif
    auto tx = require(db.begin_transaction());
    seed(db);
    predicates(db);
    counts(db);
    runtime(db);
    mutations(db);
    require(tx.rollback());
}
