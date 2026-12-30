#include "../common/dataset.hpp"
#include "backend.hpp"

namespace bench {

struct p8_stock
{
    [[=refql::primary_key{}]] int id;
    int units;
    int revision;
};

constexpr auto key = refql::field<^^p8_stock::id>;
constexpr auto units = refql::field<^^p8_stock::units>;
constexpr auto revision = refql::field<^^p8_stock::revision>;
constexpr int requests = 1024;

auto merge(int i)
{
    return refql::upsert(p8_stock{i, 5, 2})
        .set(units, units + refql::excluded(units))
        .set(revision, refql::excluded(revision))
        .where(revision < refql::excluded(revision));
}

enum class change { insert, copy, update, erase, none };

void add(db_type& db, std::string name, change effect, auto run)
{
    benchmark::RegisterBenchmark("oneshot/" + name, [=, &db](benchmark::State& state) {
        auto tx = take(db.begin_transaction());
        take(refql::create_table<p8_stock>(db));
        take(db.execute("INSERT INTO public.p8_stock SELECT i, i%50, 1 FROM generate_series(1,100000) AS i"));
        run(db, [&](auto execute) {
            int i = 0;
            for (auto _ : state) {
                auto result = execute(++i);
                if constexpr (std::same_as<decltype(result), std::vector<int>>) {
                    int expected = i % 50 + (effect == change::update ? 5 : 0);
                    check(result.size() == 1 && result.front() == expected);
                } else {
                    check(result == 1);
                }
                benchmark::DoNotOptimize(result);
            }
            check(i == requests);
        });
        state.SetItemsProcessed(state.iterations());

        const int offset = effect == change::insert || effect == change::copy ? cardinality : 0;
        auto rows = take(refql::execute(db, refql::select<p8_stock>()
            .where(key.between(offset + 1, offset + requests)).order_by(key.ascending())));
        check(rows.size() == (effect == change::erase ? 0u : requests));
        for (std::size_t n = 0; n < rows.size(); ++n) {
            int i = static_cast<int>(n) + 1;
            check(rows[n].id == offset + i && rows[n].units == i % 50 + (effect == change::update ? 5 : 0));
            check(rows[n].revision == (effect == change::update ? 2 : 1));
        }
        check(!take(db.execute("SELECT name FROM pg_prepared_statements WHERE name LIKE 'refql_%'")).row_count());
        take(tx.rollback());
    })->Iterations(requests)->UseRealTime();
}

void suite(db_type& db)
{
    auto once = [&](std::string name, change effect, auto build) {
        add(db, name, effect, [=](auto& db, auto time) {
            time([&](int i) { return take(refql::execute(db, build(i))); });
        });
    };
    auto insert = [](int i) { return refql::insert(p8_stock{cardinality + i, i % 50, 1}); };
    once("insert", change::insert, insert);
    once("insert_returning", change::insert, [=](int i) { return insert(i).returning(units); });
    once("insert_select", change::copy, [](int i) {
        return refql::insert_select<p8_stock>(refql::select<p8_stock>().where(key == i)
            .project(key + cardinality, units, revision));
    });
    once("upsert", change::update, merge);
    once("upsert_returning", change::update, [](int i) { return merge(i).returning(units); });
    once("update_returning", change::update, [](int i) {
        return refql::update<p8_stock>().set(units, units + 5).set(revision, 2).where(key == i).returning(units);
    });
    once("erase_returning", change::erase, [](int i) {
        return refql::erase<p8_stock>().where(key == i).returning(units);
    });
    add(db, "prepare_close", change::none, [](auto& db, auto time) {
        time([&](int) {
            auto stmt = take(db.prepare("SELECT units FROM public.p8_stock WHERE id = $1"));
            auto count = stmt.parameter_count();
            take(stmt.close());
            return count;
        });
    });
    add(db, "reuse_control", change::update, [](auto& db, auto time) {
        auto plan = take(refql::prepare_insert(db, merge(1)));
        time([&](int i) { return take(plan.execute(merge(i))); });
    });
}
} // namespace bench

int main(int argc, char** argv) try
{
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv)) return 2;
    bench::database storage("server");
    bench::suite(storage.db);
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
