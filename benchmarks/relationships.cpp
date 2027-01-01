#include <algorithm>
#include <array>
#include <unordered_map>

#include <benchmark/benchmark.h>
#include <refql/relationships.hpp>

#include "common/counting_resource.hpp"
#include "driver_query.hpp"
#ifdef DB_sqlite
#include <refql/sqlite/pmr.hpp>
#else
#include <refql/postgres/pmr.hpp>
#endif

namespace {

struct [[=refql::table{"m23_parent"}]] parent
{
    [[=refql::primary_key{}]] int id;
    std::string label;
};

struct [[=refql::table{"m23_child"}]] child
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^parent::id}]] int owner;
};

struct [[=refql::table{"m23_link"}]] junction
{
    [[=refql::foreign_key{^^parent::id}]] int owner;
    [[=refql::foreign_key{^^child::id}]] int item;
};

using graph = std::vector<std::tuple<parent, std::vector<child>>>;
constexpr auto id = refql::field<^^parent::id>;
constexpr auto owner = refql::field<^^child::owner>;
constexpr auto item = refql::field<^^child::id>;

void fixture(driver::connection& db)
{
    take(refql::create_table<parent>(db));
    take(refql::create_table<child>(db));
    take(refql::create_table<junction>(db));
#ifdef DB_sqlite
    take(db.execute("WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<1000)"
                    " INSERT INTO m23_parent SELECT i,printf('%0128d',i) FROM n"));
    take(db.execute("WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<100000)"
                    " INSERT INTO m23_child SELECT i,1+(i-1)/100 FROM n"));
#else
    take(db.execute("INSERT INTO m23_parent SELECT i,lpad(i::text,128,'0') FROM generate_series(1,1000) i"));
    take(db.execute("INSERT INTO m23_child SELECT i,1+(i-1)/100 FROM generate_series(1,100000) i"));
#endif
    take(db.execute("INSERT INTO m23_link SELECT owner,id FROM m23_child"));
    take(db.execute("CREATE INDEX m23_owner ON m23_child(owner)"));
    take(db.execute("CREATE INDEX m23_source ON m23_link(owner)"));
    for (auto table : {"m23_parent", "m23_child", "m23_link"})
        take(db.execute(std::string("ANALYZE ") + table));
}

void verify(const auto& rows)
{
    if (rows.size() != 1000) throw std::runtime_error("wrong parent count");
    int n = 0;
    for (auto& [root, children] : rows) {
        if (root.id != ++n || root.label.size() != 128 || children.size() != 100)
            throw std::runtime_error("wrong relationship group");
        std::array<bool, 100> seen{};
        for (auto& c : children) {
            int i = c.id - 100 * (n - 1) - 1;
            if (i < 0 || i >= 100 || c.owner != n || std::exchange(seen[i], true))
                throw std::runtime_error("wrong child");
        }
    }
}

// Treat the existing parents as books. Both junctions share their targets
// across books. Each (book, target) pair occurs once per collection.
struct [[=refql::table{"m23_author"}]] author
{
    [[=refql::primary_key{}]] int id;
    std::string name;
};

struct [[=refql::table{"m23_category"}]] category
{
    [[=refql::primary_key{}]] int id;
    std::string name;
};

struct [[=refql::table{"m23_book_author"}]] book_author
{
    [[=refql::foreign_key{^^parent::id}]] int book_id;
    [[=refql::foreign_key{^^author::id}]] int author_id;
};

struct [[=refql::table{"m23_book_category"}]] book_category
{
    [[=refql::foreign_key{^^parent::id}]] int book_id;
    [[=refql::foreign_key{^^category::id}]] int category_id;
};

struct [[=refql::table{"m23_review"}]] review
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^parent::id}]] int book_id;
    std::string body;
};

using catalog = std::vector<std::tuple<parent, std::vector<author>, std::vector<category>, std::vector<review>>>;

void catalog_fixture(driver::connection& db)
{
    take(refql::create_table<author>(db));
    take(refql::create_table<category>(db));
    take(refql::create_table<book_author>(db));
    take(refql::create_table<book_category>(db));
    take(refql::create_table<review>(db));
    take(db.execute("INSERT INTO m23_author SELECT id,substr(label,113) FROM m23_parent WHERE id<=500"));
    take(db.execute("INSERT INTO m23_category SELECT id,substr(label,121) FROM m23_parent WHERE id<=100"));
    take(db.execute("INSERT INTO m23_book_author SELECT b.id,1+((b.id-1)*3+n.id-1)%500"
                    " FROM m23_parent b CROSS JOIN m23_parent n WHERE n.id<=3"));
    take(db.execute("INSERT INTO m23_book_category SELECT b.id,1+((b.id-1)*5+n.id-1)%100"
                    " FROM m23_parent b CROSS JOIN m23_parent n WHERE n.id<=5"));
    take(db.execute("INSERT INTO m23_review SELECT (b.id-1)*20+n.id,b.id,substr(b.label,69)||substr(n.label,125)"
                    " FROM m23_parent b CROSS JOIN m23_parent n WHERE n.id<=20"));
    take(db.execute("CREATE UNIQUE INDEX m23_credit ON m23_book_author(book_id,author_id)"));
    take(db.execute("CREATE UNIQUE INDEX m23_class ON m23_book_category(book_id,category_id)"));
    take(db.execute("CREATE INDEX m23_reviews ON m23_review(book_id)"));
    for (auto table : {"m23_author", "m23_category", "m23_book_author", "m23_book_category", "m23_review"})
        take(db.execute(std::string("ANALYZE ") + table));
}

void verify_catalog(const catalog& rows, int books)
{
    auto padded = [](int key, std::size_t width) {
        auto digits = std::to_string(key);
        return std::string(width - digits.size(), '0') + digits;
    };
    if (std::ssize(rows) != books)
        throw std::runtime_error("wrong catalog size");
    int key = 0;
    for (const auto& [book, authors, categories, reviews] : rows) {
        ++key;
        if (book.id != key || book.label != padded(key, 128)
            || authors.size() != 3 || categories.size() != 5 || reviews.size() != 20)
            throw std::runtime_error("wrong catalog group");
        auto check_links = [&](const auto& links, int targets, int width) {
            for (int i = 0; i < std::ssize(links); ++i) {
                int target = 1 + ((key - 1) * static_cast<int>(links.size()) + i) % targets;
                auto it = std::ranges::find_if(links, [=](const auto& link) { return link.id == target; });
                if (it == links.end() || it->name != padded(target, width))
                    throw std::runtime_error("wrong junction target");
            }
        };
        check_links(authors, 500, 16);
        check_links(categories, 100, 8);
        for (int i = 1; i <= 20; ++i) {
            auto it = std::ranges::find(reviews, (key - 1) * 20 + i, &review::id);
            if (it == reviews.end() || it->book_id != key || it->body != padded(key, 60) + padded(i, 4))
                throw std::runtime_error("wrong review");
        }
    }
}

// Let the join return rows in any order. Sort only the final books and
// retain one copy of each related record per book, including shared authors.
template<bool Borrow>
catalog regroup(driver::connection& db, const auto& query, int books)
{
    catalog rows;
    rows.reserve(books);
    std::unordered_map<int, std::size_t> positions;
    positions.reserve(books);
    std::size_t count = 0;
    auto read = [&](auto& row) {
        ++count;
        auto& [key, title, writer, name, topic, category_name, review_id, body] = row;
        auto [pos, inserted] = positions.try_emplace(key, rows.size());
        if (inserted) {
            rows.emplace_back();
            auto& [book, authors, categories, reviews] = rows.back();
            book = {key, std::string(std::move(title))};
            authors.reserve(3);
            categories.reserve(5);
            reviews.reserve(20);
        }
        auto& [book, authors, categories, reviews] = rows[pos->second];
        if (std::ranges::find(authors, writer, &author::id) == authors.end())
            authors.push_back({writer, std::string(std::move(name))});
        if (std::ranges::find(categories, topic, &category::id) == categories.end())
            categories.push_back({topic, std::string(std::move(category_name))});
        if (std::ranges::find(reviews, review_id, &review::id) == reviews.end())
            reviews.push_back({review_id, key, std::string(std::move(body))});
    };
    if constexpr (Borrow) {
        take(refql::for_each_view(db, query, read));
    } else {
        for (auto& row : take(refql::execute(db, query)))
            read(row);
    }
    if (count != std::size_t(books) * 3 * 5 * 20)
        throw std::runtime_error("unexpected joined row count");
    std::ranges::sort(rows, {}, [](const auto& row) { return std::get<0>(row).id; });
    return rows;
}

void measure_catalog(driver::connection& db, int books)
{
    auto roots = refql::select<parent>().where(id <= books);
    auto related = roots.order_by(id.ascending())
        .include(refql::through<^^book_author>)
        .include(refql::through<^^book_category>)
        .include(refql::to_many(refql::field<^^review::book_id>));
    auto joined = roots.inner_join(refql::source<book_author>, refql::field<^^book_author::book_id>)
        .inner_join(refql::source<author>, refql::field<^^book_author::author_id>)
        .inner_join(refql::source<book_category>, refql::field<^^book_category::book_id>)
        .inner_join(refql::source<category>, refql::field<^^book_category::category_id>)
        .inner_join(refql::source<review>, refql::field<^^review::book_id>)
        .project(id, refql::field<^^parent::label>, refql::field<^^author::id>, refql::field<^^author::name>,
                 refql::field<^^category::id>, refql::field<^^category::name>,
                 refql::field<^^review::id>, refql::field<^^review::body>);

    auto measure_case = [books](std::string strategy, int result_rows, int text_bytes, auto run) {
        verify_catalog(run(), books);
        auto name = "relationships/catalog/" + std::to_string(books) + "/" + strategy;
        benchmark::RegisterBenchmark(name.c_str(), [=](benchmark::State& state) {
            for (auto _ : state) {
                auto rows = run();
                benchmark::DoNotOptimize(rows);
            }
            state.SetItemsProcessed(state.iterations() * books);
            state.counters["result_rows"] = result_rows;
            state.counters["text_bytes"] = text_bytes;
        })->UseRealTime();
    };
    // Logical text returned by the database, excluding numbers and protocol framing.
    int combinations = books * 3 * 5 * 20;
    int joined_text = combinations * (128 + 16 + 8 + 64);
    measure_case("through", books * (1 + 3 + 5 + 20), books * (128 + 3 * 16 + 5 * 8 + 20 * 64),
                 [=, &db] { return take(refql::execute(db, related)); });
    measure_case("join", combinations, joined_text, [=, &db] { return regroup<false>(db, joined, books); });
    measure_case("join_view", combinations, joined_text, [=, &db] { return regroup<true>(db, joined, books); });
}

// M24. Prepare all alternatives outside the timed loop and check the same
// ordered output, including the IDs of all qualifying parents.
void measure_predicate(driver::connection& db, std::string name, auto query, auto expected)
{
    benchmark::RegisterBenchmark(("predicates/" + name).c_str(), [&db, query, expected](benchmark::State& state) {
        auto prepared = take(refql::prepare_select(db, query));
        if (take(prepared.execute(query)) != expected)
            throw std::runtime_error("incorrect relationship predicate result");
        for (auto _ : state) {
            auto rows = take(prepared.execute(query));
            benchmark::DoNotOptimize(rows);
        }
        state.counters["output_rows"] = expected.size();
    })->UseRealTime();
}

struct [[=refql::sql_view{"m24_children"}]] child_totals { int key_id; std::int64_t n; };
struct [[=refql::sql_view{"m24_reviews"}]] review_totals { int key_id; std::int64_t n; };

template<class Totals, class Field>
void predicate_cases(driver::connection& db, int per_parent, Field fk, auto target)
{
    using entity = typename Field::owner_type;
    auto parents = refql::select<parent>();
    auto path = refql::to_many(fk);
    auto joined = parents.inner_join(refql::source<entity>, fk);
    auto prefix = std::to_string(per_parent) + "/";
    for (int matches : {10, 1000}) {
        int cutoff = (1000 - matches) * per_parent;
        std::vector<int> expected;
        for (int i = 1001 - matches; i <= 1000; ++i)
            expected.push_back(i);
        auto tag = prefix + std::to_string(matches) + "/";
        auto filter = target > cutoff;
        measure_predicate(db, tag + "exists",
            parents.where_has(path.where(filter)).order_by(id.ascending()).project(id), expected);
        measure_predicate(db, tag + "distinct",
            joined.where(filter).distinct().order_by(id.ascending()).project(id), expected);
        if constexpr (std::same_as<entity, child>) {
            constexpr auto links = refql::through<^^junction::owner, ^^junction::item>;
            auto linked = parents.inner_join(refql::source<junction>, refql::field<^^junction::owner>)
                .inner_join(refql::source<child>, refql::field<^^junction::item>);
            measure_predicate(db, tag + "through_exists",
                parents.where_has(links.where(filter)).order_by(id.ascending()).project(id), expected);
            measure_predicate(db, tag + "through_distinct",
                linked.where(filter).distinct().order_by(id.ascending()).project(id), expected);
        }
    }

    std::vector<std::tuple<int, std::int64_t>> expected;
    for (int i = 1; i <= 1000; ++i)
        expected.emplace_back(i, per_parent);
    measure_predicate(db, prefix + "correlated",
        parents.order_by(id.ascending()).project(id, refql::related_count(path)), expected);
    measure_predicate(db, prefix + "grouped",
        joined.group_by(id).order_by(id.ascending()).project(id, refql::count()), expected);
    constexpr auto key = refql::field<^^Totals::key_id>;
    measure_predicate(db, prefix + "preaggregated",
        refql::select<Totals>().order_by(key.ascending()).project(key, refql::field<^^Totals::n>), expected);
}

void measure_predicates(driver::connection& db)
{
    // Ordinary views let the handwritten derived tables use the same
    // prepared statement and decoder as the correlated and grouped reads.
    take(db.execute("CREATE VIEW m24_children AS SELECT p.id AS key_id, c.n FROM m23_parent p"
                    " JOIN (SELECT owner,COUNT(*) AS n FROM m23_child GROUP BY owner) c ON p.id=c.owner"));
    take(db.execute("CREATE VIEW m24_reviews AS SELECT p.id AS key_id, r.n FROM m23_parent p"
                    " JOIN (SELECT book_id,COUNT(*) AS n FROM m23_review GROUP BY book_id) r ON p.id=r.book_id"));
    predicate_cases<child_totals>(db, 100, owner, item);
    predicate_cases<review_totals>(db, 20, refql::field<^^review::book_id>, refql::field<^^review::id>);
}

void measure(const char* name, auto run)
{
    run([](const auto& rows) { verify(rows); });
    benchmark::RegisterBenchmark(name, [run](benchmark::State& state) {
        for (auto _ : state)
            run([](auto&& rows) { benchmark::DoNotOptimize(rows); });
        state.SetItemsProcessed(state.iterations() * 100000);
    })->UseRealTime();
}
} // namespace

int main(int argc, char** argv)
try {
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv)) return 2;
#ifdef DB_sqlite
    auto db = take(driver::connection::open(":memory:"));
#else
    const auto* info = std::getenv("REFQL_BENCH_POSTGRES");
    if (!info || !*info) return 2;
    auto db = take(driver::connection::open(info));
#endif
    auto tx = take(db.begin_transaction());
    fixture(db);
    catalog_fixture(db);
    measure_predicates(db);
    measure_catalog(db, 50);
    measure_catalog(db, 1000);
    auto roots = refql::select<parent>().order_by(id.ascending());
    auto query = roots.include(refql::to_many(owner));
    auto via = roots.include(refql::through<^^junction>);
    auto plan = take(refql::prepare_select(db, query));
    auto flat = roots.inner_join(refql::source<child>, owner)
        .project(id, refql::field<^^parent::label>, item, owner);
    auto linked = roots.inner_join(refql::source<junction>, refql::field<^^junction::owner>)
        .inner_join(refql::source<child>, refql::field<^^junction::item>)
        .project(id, refql::field<^^parent::label>, item, owner);
    auto flat_regroup = [&](const auto& selection, auto consume) {
        graph rows;
        rows.reserve(1000);
        auto records = take(refql::execute(db, selection));
        for (auto& [key, label, value, fk] : records) {
            if (rows.empty() || std::get<0>(rows.back()).id != key)
                rows.emplace_back(parent{key, std::move(label)}, std::vector<child>{});
            std::get<1>(rows.back()).push_back({value, fk});
        }
        consume(rows);
    };
    measure("relationships/flat_regroup", [&](auto consume) { flat_regroup(flat, consume); });
    measure("relationships/through_join", [&](auto consume) { flat_regroup(linked, consume); });
    auto children = [](int key) { return refql::select<child>().where(owner == key); };
    auto lookup = take(refql::prepare_select(db, children(1)));
    measure("relationships/n_plus_one", [&](auto consume) {
        graph rows;
        rows.reserve(1000);
        for (auto& r : take(refql::execute(db, roots))) {
            auto values = take(lookup.execute(children(r.id)));
            rows.emplace_back(std::move(r), std::move(values));
        }
        consume(rows);
    });
    measure("relationships/include", [&](auto consume) { consume(take(refql::execute(db, query))); });
    measure("relationships/prepared", [&](auto consume) { consume(take(plan.execute(query))); });
    measure("relationships/through", [&](auto consume) { consume(take(refql::execute(db, via))); });
    measure("relationships/arena", [&](auto consume) {
        std::pmr::monotonic_buffer_resource arena;
        consume(take(refql::execute(db, query, refql::pmr::memory_resource{arena, 1000})));
    });
    bench::counting_resource upstream;
    {
        std::pmr::monotonic_buffer_resource arena(&upstream);
        bench::counting_resource clients(arena);
        verify(take(refql::execute(db, query, refql::pmr::memory_resource{clients, 1000})));
        std::cout << "PMR requests " << clients.stats().allocations << ", upstream "
                  << upstream.stats().allocations << ", peak bytes " << upstream.stats().peak << '\n';
    }
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
    take(tx.rollback());
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
