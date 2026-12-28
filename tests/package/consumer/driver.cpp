#include <refql/connection_pool.hpp>
#include <refql/connection_pool.hpp>
#include <cstdlib>

#ifdef USE_SQLITE
#include <refql/sqlite.hpp>
#include <refql/sqlite.hpp>
#else
#include <refql/postgres.hpp>
#include <refql/postgres.hpp>
#endif

#if defined(__cpp_impl_reflection) || __cplusplus != 202002L
#error "A driver must support a C++20 consumer without reflection"
#endif

bool check_pool(auto factory, bool connect)
{
    auto pool = refql::make_pool(std::move(factory));
    if (!pool || pool->stats().total)
        return false;
    if (connect && !refql::with_transaction(*pool, [](auto& db) -> refql::result<void> {
            auto stmt = db.prepare("SELECT 1");
            if (!stmt)
                return refql::unexpected(std::move(stmt.error()));
            return {};
        }))
        return false;
    return pool->shutdown() && pool->stats().closed;
}

int main()
{
#ifdef USE_SQLITE
    if (!check_pool(refql::sqlite::connection_factory{":memory:"}, true))
        return 2;
    auto db = refql::sqlite::connection::open(":memory:");
    if (!db)
        return 1;
    auto tx = db->begin_transaction();
    if (!tx)
        return 1;
    auto mark = tx->make_savepoint();
    return !mark || !db->execute("CREATE TABLE example (id INTEGER)") || !mark->commit() || !tx->commit();
#else
    auto info = std::getenv("REFQL_TEST_POSTGRES");
    if (!check_pool(refql::postgres::connection_factory{info ? info : ""}, info && *info))
        return 2;
    auto uuid = refql::postgres::uuid::parse("550e8400-e29b-41d4-a716-446655440000");
    return !uuid || refql::postgres::client_version() < 170000;
#endif
}
