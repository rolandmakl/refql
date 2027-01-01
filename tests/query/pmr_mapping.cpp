#ifdef DB_sqlite
#include "../sqlite/check.hpp"
#include <refql/sqlite/pmr.hpp>
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
#include <refql/postgres/pmr.hpp>
namespace driver = refql::postgres;
#endif
#include "../shared/pmr_domain.hpp"
#include <refql/pmr.hpp>
#include <refql/async/mapping.hpp>
#include "../../benchmarks/common/counting_resource.hpp"

using test::require;
namespace ra = refql::async;

struct [[=refql::table{"refql_pmr_entry"}]] entry
{
    [[=refql::primary_key{}]] int id;
    std::string title;
    std::optional<label> name;
    std::vector<std::byte> bytes;
};
struct summary { std::string title; int id; };
constexpr auto id = refql::field<^^entry::id>;
constexpr auto title = refql::field<^^entry::title>;
constexpr auto name_field = refql::field<^^entry::name>;

void check_reads(driver::connection& db, bench::counting_resource& arena)
{
    refql::pmr::memory_resource memory{arena, 2};
    auto check = [&](const auto& row) {
        CHECK(row.title.size() == 512 && row.title.get_allocator().resource() == &arena);
        CHECK(row.name && row.name->text.size() == 300 && row.name->get_allocator().resource() == &arena);
        CHECK(row.bytes.size() == 64 && row.bytes.get_allocator().resource() == &arena);
    };
    std::vector<entry> data{{1, std::string(512, 'x'), label(std::string(300, 'y')), std::vector<std::byte>(64)},
                            {2, "", std::nullopt, {}}};
    check(refql::pmr::materialize(data.front(), arena));
    auto keys = require(refql::insert_many(db, data, memory, refql::batch_size{1}));
    CHECK(keys.size() == 2 && keys.front() == 1 && keys.get_allocator().resource() == &arena);
    check(*require(refql::find<entry>(db, 1, memory)));
    CHECK(!require(refql::find<entry>(db, 3, memory)));
    auto all = require(refql::list<entry>(db, memory));
    CHECK(all.size() == 2 && all.get_allocator().resource() == &arena);
    std::array input{1, 3, 2, 1};
    auto found = require(refql::find_many<entry>(db, input, memory, refql::batch_size{2}));
    CHECK(found.get_allocator().resource() == &arena && found.size() == 4 && !found[1] && !found[2]->name);
    check(*found[3]);
    auto lookup = require(refql::prepare_find_many<entry>(db, input.size()));
    check(*require(lookup.execute(input, memory)).front());
    CHECK(!lookup.execute(keys, memory));
    auto single = require(refql::prepare_find<entry>(db));
    check(*require(single.execute(1, memory)));
    auto list = require(refql::prepare_list<entry>(db));
    CHECK(require(list.execute(memory)).get_allocator().resource() == &arena);

    auto decoder = memory.decoder<summary>();
    auto read = [&](const char* sql) {
#ifdef DB_sqlite
        auto stmt = require(db.prepare(sql));
        return decoder.decode(test::next(stmt));
#else
        auto result = require(db.execute(sql));
        return decoder.decode(require(result.row(0)));
#endif
    };
    CHECK(require(read("SELECT title,id FROM refql_pmr_entry WHERE id=1")).title.get_allocator().resource() == &arena);
    CHECK(require(read("SELECT id,title FROM refql_pmr_entry WHERE id=2")).id == 2);
    CHECK(!read("SELECT id,id FROM refql_pmr_entry WHERE id=1"));
    CHECK(!read("SELECT id,id AS title FROM refql_pmr_entry WHERE id=1"));

    auto query = refql::select<entry>().order_by(id.ascending());
    check(*require(refql::first(db, query, memory)));
    CHECK(!refql::one(db, query, memory));
    CHECK(!require(refql::one(db, refql::select<entry>().where(id == 3), memory)));
    auto update = refql::update<entry>().set(title, data.front().title).where(id == 1).returning(title);
    auto changed = require(refql::execute(db, update, memory));
    CHECK(changed.size() == 1 && changed.front().get_allocator().resource() == &arena);
    auto inserted = refql::upsert(data.front()).returning(title);
    CHECK(require(refql::execute(db, inserted, memory)).front().get_allocator().resource() == &arena);
    auto rows = require(refql::execute(db, query, memory));
    static_assert(std::same_as<decltype(rows), refql::pmr::vector<refql::pmr::record<entry>>>);
    check(rows.front());
    CHECK(!rows.back().name && rows.back().bytes.get_allocator().resource() == &arena);
    auto prepared = require(refql::prepare_select(db, query));
    check(require(prepared.execute(query, memory)).front());
    {
        std::pmr::monotonic_buffer_resource other;
        auto repeat = require(prepared.execute(query, refql::pmr::memory_resource{other}));
        CHECK(repeat.front().title.get_allocator().resource() == &other);
        CHECK(repeat.front().name->get_allocator().resource() == &other);
    }
    CHECK(require(prepared.execute(query)).front().title == data.front().title);
    {
        auto cursor = require(prepared.stream(query, memory));
        auto first = require(cursor.next());
        require(cursor.close());
        check(*first);
    }
    auto scalar = require(refql::execute(db, query.project(title), memory));
    CHECK(scalar.front().get_allocator().resource() == &arena);
    auto pair = require(refql::execute(db, query.project(title, name_field), memory));
    CHECK(std::get<1>(pair.front())->get_allocator().resource() == &arena);
    auto named = require(refql::execute(db, query.project<summary>(), memory));
    CHECK(named.front().title.get_allocator().resource() == &arena);
    auto mapped = query.project<summary>(refql::into<^^summary::id>(id), refql::into<^^summary::title>(title));
    CHECK(require(refql::execute(db, mapped, memory)).front().title.get_allocator().resource() == &arena);

    auto runtime = query.dynamic();
    auto field = require(runtime.resolve("title"));
    auto selected = require(runtime.project(field, require(runtime.resolve("id"))));
    auto slot = require(selected.projection.locate(title));
    auto dynamic = require(refql::execute(db, selected, memory));
    CHECK(require(dynamic.front().get_ref(slot)).get().get_allocator().resource() == &arena);
    CHECK(!dynamic.front().get_ref(name_field));
    CHECK(require(std::move(dynamic.front()).take(title)).get_allocator().resource() == &arena);
    auto plan = require(refql::prepare_select(db, selected));
    auto reordered = require(runtime.project(require(runtime.resolve("id")), field));
    CHECK(!plan.execute_batch(reordered, memory));
    auto batch = require(plan.execute_batch(selected, memory));
    CHECK(batch.size() == 2 && batch[0].size() == 2);
    auto view = batch[0];
    CHECK(require(view.get_ref(title)).get().get_allocator().resource() == &arena);
    auto cursor = require(refql::stream(db, selected, memory));
    auto first = require(cursor.next());
    require(cursor.close());
    CHECK(require(first->get_ref(slot)).get().get_allocator().resource() == &arena);
    auto grouped = require(refql::dynamic_select<entry>().group_by(field)).project(refql::group_keys, refql::count());
    auto groups = require(refql::execute(db, grouped, memory));
    CHECK(require(std::get<0>(groups.front()).get_ref(title)).get().get_allocator().resource() == &arena);
    try {
        (void)refql::execute(db, query, refql::pmr::memory_resource{*std::pmr::null_memory_resource()});
        CHECK(false);
    } catch (const std::bad_alloc&) {}
    CHECK(require(refql::execute(db, query)).size() == 2);
}

int main()
{
#ifdef DB_sqlite
    auto factory = driver::connection_factory{":memory:"};
#else
    auto info = std::getenv("REFQL_TEST_POSTGRES");
    if (!info || !*info)
        return 77;
    auto factory = driver::connection_factory{info};
#endif
    std::pmr::synchronized_pool_resource arena;
    refql::pmr::memory_resource memory{arena};
    auto workers = require(ra::make_pool(factory));
    require(workers.submit([](auto& db) {
        require(refql::create_table<entry>(db));
        bench::counting_resource resource;
        check_reads(db, resource);
        CHECK(resource.stats().live == 0);
        return refql::result<void>{};
    }).get());
    auto query = refql::select<entry>().order_by(id.ascending());
    auto rows = require(ra::execute(workers, query, memory).get());
    CHECK(rows.front().title.get_allocator().resource() == &arena);
    CHECK(require(ra::find<entry>(workers, 1, memory).get())->name->get_allocator().resource() == &arena);
    auto found = require(ra::find_many<entry>(workers, {2, 1}, memory).get());
    CHECK(found[1]->bytes.get_allocator().resource() == &arena);
    try {
        (void)ra::execute(workers, query, refql::pmr::memory_resource{*std::pmr::null_memory_resource()}).get();
        CHECK(false);
    } catch (const std::bad_alloc&) {}
    CHECK(require(ra::list<entry>(workers, memory).get()).size() == 2);
    auto projected = require(query.project(require(query.resolve("title"))));
    auto batch = require(ra::execute_batch(workers, projected, memory).get());
    auto view = batch[0];
    CHECK(require(view.get_ref(title)).get().get_allocator().resource() == &arena);
    auto batch_plan = require(ra::prepare_select(workers, projected).get());
    CHECK(require(batch_plan.execute_batch(projected, memory).get()).size() == 2);
    auto plan = require(ra::prepare_select(workers, query).get());
    CHECK(require(plan.execute(query, memory).get()).get_allocator().resource() == &arena);
#ifdef DB_postgres
    auto stream = ra::stream(plan, query, {.capacity = 1}, memory, driver::chunked{2});
#else
    auto stream = ra::stream(plan, query, {.capacity = 1}, memory);
#endif
    CHECK(require(stream.next().get())->title.get_allocator().resource() == &arena);
    CHECK(!require(stream.next().get())->name);
    CHECK(!require(stream.next().get()));
    require(workers.submit([](auto& db) { return db.execute("DROP TABLE refql_pmr_entry"); }).get());
}
