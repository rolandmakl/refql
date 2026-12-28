#include <refql/async/mapping.hpp>
#include <refql/async/mapping.hpp>
#include <refql/connection_pool.hpp>
#include <refql/crud.hpp>
#include <refql/query.hpp>
#ifdef USE_SQLITE
#include <refql/sqlite.hpp>
#endif
#ifdef USE_POSTGRES
#include <refql/postgres.hpp>
#endif

#include <cstdlib>

struct installed_item
{
    [[=refql::primary_key{}]] int id;
};

struct [[=refql::sql_view{"installed_view"}]] installed_view
{
    int id;
};

bool check(auto& db)
{
    auto tx = db.begin_transaction();
    if (!tx || !refql::create_table<installed_item>(db) || !refql::insert(db, installed_item{42}))
        return false;
    auto mark = tx->make_savepoint();
    if (!mark || !refql::create_view(db, refql::select<installed_item>().project<installed_view>())
        || !mark->commit() || !refql::view_exists<installed_view>(db).value_or(false))
        return false;
    auto rows = refql::execute(db, refql::select<installed_view>());
    return rows && rows->size() == 1 && rows->front().id == 42 && tx->rollback();
}

bool check_mapped_pool(auto factory)
{
    auto pool = refql::make_pool(factory);
    if (!pool)
        return false;
    auto run = [](auto& db) -> refql::result<bool> { return check(db); };
    if (!refql::with_connection(*pool, run).value_or(false) || pool->stats().idle != 1)
        return false;
    auto workers = refql::async::make_pool(std::move(factory));
    if (!workers || !workers->submit(run).get().value_or(false))
        return false;
    auto rows = refql::async::execute(*workers, refql::select<installed_item>(),
                                     {.deadline = refql::async::clock::now()}).get();
    return !rows && refql::async::error_of(rows.error()) == refql::async::errc::deadline_exceeded;
}

int main()
{
#ifdef USE_SQLITE
    if (!check_mapped_pool(refql::sqlite::connection_factory{":memory:"}))
        return 1;
#endif
#ifdef USE_POSTGRES
    if (refql::postgres::schema_sql<installed_item>().empty())
        return 2;
    if (auto info = std::getenv("REFQL_TEST_POSTGRES"); info && *info) {
        if (!check_mapped_pool(refql::postgres::connection_factory{info}))
            return 3;
    }
#endif
}
