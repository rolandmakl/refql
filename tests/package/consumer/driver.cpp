#ifdef USE_SQLITE
#include <refql/sqlite.hpp>
#include <refql/sqlite.hpp>
#else
#include <refql/postgres.hpp>
#include <refql/postgres.hpp>
#endif

#ifdef __cpp_impl_reflection
#error "A driver enabled reflection on a C++23 consumer"
#endif

int main()
{
#ifdef USE_SQLITE
    auto db = refql::sqlite::connection::open(":memory:");
    if (!db)
        return 1;
    auto tx = db->begin_transaction();
    if (!tx)
        return 1;
    auto mark = tx->make_savepoint();
    return !mark || !db->execute("CREATE TABLE example (id INTEGER)") || !mark->commit() || !tx->commit();
#else
    auto uuid = refql::postgres::uuid::parse("550e8400-e29b-41d4-a716-446655440000");
    return !uuid || refql::postgres::client_version() < 170000;
#endif
}
