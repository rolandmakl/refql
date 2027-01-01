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

struct book { [[=refql::primary_key{}]] int id; std::string title; };
struct author { [[=refql::primary_key{}]] int id; std::string name; };
struct credit {
    [[=refql::foreign_key{^^book::id}]] int book_id;
    [[=refql::foreign_key{^^author::id}]] int author_id;
    int position;
};
struct report { std::string title; std::vector<author> authors; };
struct details { book info; std::vector<author> authors; };
constexpr auto authors = refql::through<^^credit::book_id, ^^credit::author_id>;
constexpr auto position_field = refql::field<^^credit::position>;
auto ordered = refql::select<book>().order_by(refql::field<^^book::id>.ascending());
auto hierarchy = ordered.include(authors.order_by(position_field.ascending()));
auto named = hierarchy.project<details>();
auto flattened = hierarchy.project<report>(refql::into<^^report::authors>(refql::included<0>),
    refql::into<^^report::title>(refql::field<^^book::title>));
auto inferred = ordered.include(refql::through<^^credit>);

void additional(driver::connection&);
void async_checks();
int main()
{
#ifdef DB_sqlite
    auto db = require(driver::connection::open(":memory:"));
#else
    auto db = test::open();
#endif
    auto tx = require(db.begin_transaction());
    require(refql::create_table<book>(db));
    require(refql::create_table<author>(db));
    require(refql::create_table<credit>(db));
    require(db.execute("INSERT INTO book VALUES (1,'one'), (2,'two'), (3,'three')"));
    require(db.execute("INSERT INTO author VALUES (1,'a'), (2,'b')"));
    require(db.execute("INSERT INTO credit VALUES (1,1,2), (1,2,1), (2,1,1)"));
    auto projected = ordered.project(refql::field<^^book::title>).include(authors);
    auto titles = require(refql::execute(db, projected));
    CHECK(std::get<0>(titles[1]) == "two" && std::get<1>(titles[1])[0].id == 1);
    auto data = require(refql::execute(db, named));
    CHECK(data.size()==3 && data[0].authors[0].name=="b" && data[2].authors.empty());
    auto plan = require(refql::prepare_select(db, flattened));
    std::pmr::monotonic_buffer_resource arena;
    auto values = require(plan.execute(flattened, refql::pmr::memory_resource{arena}));
    static_assert(std::same_as<decltype(values)::value_type, refql::pmr::result_t<report>>);
    static_assert(std::same_as<refql::pmr_result_t<report>, refql::pmr::result_t<report>>);
    static_assert(std::same_as<decltype(values)::value_type, refql::pmr::result_t<decltype(flattened)>>);
    CHECK(values[0].authors[1].name.get_allocator().resource()==&arena);
    auto cursor = require(refql::stream(db, inferred, refql::relationship_page{1}));
    CHECK(require(cursor.next()).has_value());
    require(cursor.close());
    auto reverse = refql::select<author>().order_by(refql::field<^^author::id>.ascending())
        .include(refql::through<^^credit>);
    CHECK(std::get<1>(require(refql::execute(db, reverse)).front()).size() == 2);

    constexpr auto by_book = refql::relationship_of<^^credit::book_id>;
    constexpr auto by_author = refql::relationship_of<^^credit::author_id>;
    constexpr auto name = refql::field<^^author::name>;
    auto deeper = ordered.include(authors.order_by(position_field.ascending()).include(refql::to_many(by_author)));
    auto deeper_rows = require(refql::execute(db, deeper));
    CHECK(std::get<1>(std::get<1>(deeper_rows[0])[1]).size() == 2);
    auto explicit_root = hierarchy.project<details>(refql::into<^^details::info>(refql::root),
        refql::into<^^details::authors>(refql::included<0>));
    CHECK(require(refql::execute(db, explicit_root))[1].info.title == "two");
    auto nested = refql::select<credit>().order_by(position_field.ascending()).include(refql::to_one(by_author));
    auto combined = ordered.include(refql::to_many(by_book, nested)).include(authors.project(name));
    auto graph = require(refql::execute(db, combined, refql::pmr::memory_resource{arena}));
    CHECK(std::get<1>(std::get<1>(graph[0])[0])->name == "b");
    CHECK(std::get<2>(graph[0]).get_allocator().resource() == &arena);
    CHECK(std::get<2>(graph[2]).empty());

    struct payload { int rank; std::string who; };
    auto credits = authors.where(position_field > 0).order_by(position_field.ascending()).limit(1).offset(1)
        .project<payload>(refql::into<^^payload::who>(name), refql::into<^^payload::rank>(position_field));
    auto page = require(refql::execute(db, ordered.limit(2).include(credits)));
    CHECK(page.size() == 2 && std::get<1>(page[0]).size() == 1 && std::get<1>(page[1]).empty());
    CHECK(std::get<1>(page[0])[0].rank == 2 && std::get<1>(page[0])[0].who == "a");

    auto title_field = require(ordered.resolve("title"));
    auto partial = require(ordered.dynamic().project(title_field)).include(authors.project(name));
    auto dynamic_roots = require(refql::execute(db, partial, refql::pmr::memory_resource{arena}));
    CHECK(std::get<0>(dynamic_roots[0]).size() == 1);
    CHECK(!std::get<0>(dynamic_roots[0]).get_ref(refql::field<^^book::id>));
    CHECK(std::get<1>(dynamic_roots[1])[0] == "a");
    auto incoming = require(refql::resolve_relationship<credit, book>("book_id"));
    auto outgoing = require(refql::resolve_relationship<credit, author>("author_id"));
    CHECK((!refql::resolve_relationship<credit, book>("author_id")));
    auto runtime = require(refql::through_keys(incoming, outgoing));
    auto selected = require(runtime.resolve(refql::source<author>, "name"));
    auto rank = require(runtime.resolve(refql::source<credit>, "position"));
    auto dynamic = ordered.dynamic().include(require(runtime.where(require(rank.greater(0)))
        .order_by(rank.ascending()).limit(1).project(selected)));
    auto prepared = require(refql::prepare_select(db, dynamic));
    auto dynamic_rows = require(prepared.execute(dynamic, refql::pmr::memory_resource{arena}));
    auto& row = std::get<1>(dynamic_rows[0])[0];
    CHECK(require(row.get_ref(name)).get() == "b");
    CHECK(require(row.get_ref(name)).get().get_allocator().resource() == &arena);
    auto changed = ordered.dynamic().include(require(runtime.where(require(rank.greater(1)))
        .order_by(rank.ascending()).limit(1).project(rank)));
    CHECK(!prepared.execute(changed));
    CHECK(!refql::execute(db, ordered.include(authors.limit(-1))));
    auto limited = ordered.where(refql::field<^^book::id> > 0).limit(2).offset(1).include(authors);
    auto pages = require(refql::stream(db, limited, refql::pmr::memory_resource{arena}, refql::relationship_page{1}));
    CHECK(std::get<0>(*require(pages.next())).id == 2);
    CHECK(std::get<0>(*require(pages.next())).id == 3);
    CHECK(!require(pages.next()));
    CHECK(!refql::stream(db, inferred, refql::relationship_page{0}));
    std::vector<book> more;
    for (int i = 4; i <= 130; ++i) more.push_back({i,"test"});
    require(refql::insert_many(db, more));
    require(db.execute("INSERT INTO credit VALUES (130,2,1)"));
    auto tail = require(plan.execute(flattened));
    CHECK(tail.size() == 130 && tail.back().authors.front().name == "b");
    additional(db);
    require(tx.rollback());
    async_checks();
}

struct [[=refql::composite_primary_key{"tenant", "number"}]] shelf
{
    int tenant;
    std::string number;
};

struct [[=refql::composite_foreign_key{refql::link{"tenant", ^^shelf::tenant},
    refql::link{"number", ^^shelf::number}}]] placement
{
    int tenant;
    std::optional<std::string> number;
    [[=refql::foreign_key{^^book::id}]] int book_id;
};

struct node
{
    [[=refql::primary_key{}]] int id;
    [[=refql::references{^^node::id}]] std::optional<int> parent;
    [[=refql::references{^^node::parent}]] std::optional<int> logical;
};

struct edge
{
    [[=refql::foreign_key{^^node::id}]] int source;
    [[=refql::foreign_key{^^node::id}]] int destination;
};

void additional(driver::connection& db)
{
    require(refql::create_table<shelf>(db));
    require(refql::create_table<placement>(db));
    require(db.execute("INSERT INTO shelf VALUES (1,'a'),(2,'a')"));
    require(db.execute("INSERT INTO placement VALUES (1,'a',1),(2,'a',2),(2,NULL,3)"));
    constexpr auto link = refql::relationship_of<^^placement::tenant, ^^placement::number>;
    constexpr auto via = refql::through_keys(link, refql::relationship_of<^^placement::book_id>);
    auto root = refql::select<shelf>().order_by(refql::field<^^shelf::tenant>.ascending());
    std::pmr::monotonic_buffer_resource arena;
    auto rows = require(refql::execute(db, root.include(via).include(refql::to_many(link)), refql::pmr::memory_resource{arena}));
    CHECK(std::get<1>(rows[0]).size() == 1 && std::get<1>(rows[1])[0].id == 2);
    CHECK(std::get<2>(rows[1])[0].number->get_allocator().resource() == &arena);
    auto same = require(refql::resolve_relationship<placement, shelf>({"tenant", "number"}));
    CHECK((!refql::resolve_relationship<placement, shelf>({"number", "tenant"})));
    auto reverse = refql::dynamic_select<placement>().order_by(refql::field<^^placement::book_id>.ascending());
    auto shelves = require(refql::execute(db, reverse.include(refql::to_one(same))));
    CHECK(std::get<1>(shelves[1])->tenant == 2 && !std::get<1>(shelves[2]));
    auto missing_shelf = reverse.where_missing(refql::to_one(same)).project(refql::field<^^placement::book_id>);
    CHECK(require(refql::execute(db, missing_shelf)) == std::vector<int>{3});
    auto tenant = root.where_has(via.where(refql::field<^^book::title> == "two"))
        .project(refql::field<^^shelf::tenant>);
    CHECK(require(refql::execute(db, tenant)) == std::vector<int>{2});
    CHECK(require(refql::execute(db, root.project(refql::related_count(refql::to_many(link)))))
        == (std::vector<std::int64_t>{1,1}));
    require(refql::create_table<node>(db));
    require(db.execute("INSERT INTO node VALUES (1,NULL,1),(2,1,NULL),(3,1,NULL),(4,500,NULL)"));
    auto nodes = refql::select<node>().order_by(refql::field<^^node::id>.ascending());
    require(refql::create_table<edge>(db));
    require(db.execute("INSERT INTO edge VALUES (1,2),(1,3),(2,3)"));
    auto links = refql::through<^^edge::source, ^^edge::destination>;
    auto key = refql::field<^^node::id>;
    auto parent_path = refql::to_one(refql::field<^^node::parent>);
    CHECK(require(refql::execute(db, nodes.where_missing(parent_path).project(key))) == (std::vector{1,4}));
    CHECK(require(refql::execute(db, nodes.where_has(links.where_has(links)).project(key))) == std::vector<int>{1});
    auto linked = require(refql::execute(db, nodes.include(links)));
    CHECK(std::get<1>(linked[0]).size() == 2 && std::get<1>(linked[1])[0].id == 3);
    auto src = require(refql::resolve_relationship<edge, node>("source"));
    CHECK(!refql::through_keys(src, src));
    auto parents = require(refql::execute(db, nodes.include(refql::to_one(refql::field<^^node::parent>))));
    CHECK(!std::get<1>(parents[0]) && std::get<1>(parents[2])->id == 1 && !std::get<1>(parents[3]));
    CHECK(!refql::execute(db, nodes.include(refql::to_one(refql::field<^^node::logical>))));
}

void async_checks()
{
    namespace ra = refql::async;
    std::pmr::synchronized_pool_resource arena;
    refql::pmr::memory_resource memory{arena};
#ifdef DB_sqlite
    auto workers = require(ra::make_pool(driver::connection_factory{":memory:"}));
#else
    auto workers = require(ra::make_pool(driver::connection_factory{std::getenv("REFQL_TEST_POSTGRES")}));
#endif
    require(workers.submit([](auto& db) {
        require(refql::create_table<node>(db));
        return db.execute("INSERT INTO node VALUES (1,NULL,NULL),(2,1,NULL)");
    }).get());
    auto query = refql::select<node>().order_by(refql::field<^^node::id>.ascending())
        .include(refql::to_many(refql::field<^^node::parent>));
    auto rows = require(ra::execute(workers, query, memory).get());
    CHECK(std::get<1>(rows.front()).get_allocator().resource() == &arena);
    auto plan = require(ra::prepare_select(workers, query).get());
    CHECK(require(plan.execute(query).get()).size() == 2);
    auto stream = ra::stream(plan, query, {.capacity = 1}, memory, refql::relationship_page{1});
    CHECK(std::get<1>(*require(stream.next().get())).size() == 1);
    CHECK(std::get<1>(*require(stream.next().get())).empty());
    CHECK(!require(stream.next().get()));
    auto children = refql::to_many(refql::field<^^node::parent>);
    auto filtered = refql::select<node>().where_has(children.where(refql::field<^^node::id> == 2))
        .project(refql::related_count(children));
    auto counts = require(ra::prepare_select(workers, filtered).get());
    auto totals = require(counts.execute(filtered, memory).get());
    CHECK(totals.size() == 1 && totals[0] == 1 && totals.get_allocator().resource() == &arena);
    auto filtered_stream = ra::stream(counts, filtered, {.capacity = 1});
    CHECK(*require(filtered_stream.next().get()) == 1);
    CHECK(!require(filtered_stream.next().get()));
    std::stop_source cancelled;
    cancelled.request_stop();
    auto result = ra::execute(workers, query, ra::submission_options{.stop = cancelled.get_token()}).get();
    CHECK(!result && ra::error_of(result.error()) == ra::errc::cancelled);
    require(workers.submit([](auto& db) { return db.execute("DROP TABLE node"); }).get());
}
