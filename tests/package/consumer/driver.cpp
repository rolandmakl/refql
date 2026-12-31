#include <refql/async.hpp>
#include <refql/async.hpp>
#include <refql/connection_pool.hpp>
#include <refql/connection_pool.hpp>
#include <cstdlib>

#ifdef USE_SQLITE
#include <refql/sqlite.hpp>
#include <refql/sqlite.hpp>
#include <refql/sqlite/pmr.hpp>
#include <refql/sqlite/parser.hpp>
namespace driver = refql::sqlite;
static_assert(refql::sqlite::codable<std::pmr::string>);
#else
#include <refql/postgres.hpp>
#include <refql/postgres.hpp>
#include <refql/postgres/pmr.hpp>
#include <refql/postgres/parser.hpp>
namespace driver = refql::postgres;
static_assert(refql::postgres::codable<std::pmr::string>);
#endif

#if defined(__cpp_impl_reflection) || __cplusplus != 202002L
#error "A driver must support a C++20 consumer without reflection"
#endif

bool check_pool(auto factory, bool connect)
{
    auto pool = refql::make_pool(factory);
    if (!pool || pool->stats().total)
        return false;
    if (connect && !refql::with_transaction(*pool, [](auto& db) -> refql::result<void> {
            auto stmt = db.prepare("SELECT 1");
            if (!stmt)
                return refql::unexpected(std::move(stmt.error()));
            return {};
        }))
        return false;
    if (!pool->shutdown() || !pool->stats().closed)
        return false;
    if (!connect)
        return true;
    auto workers = refql::async::make_pool(std::move(factory));
    if (!workers || !workers->submit([](auto& db) -> refql::result<bool> {
            return refql::pool_reusable(db);
        }).get().value_or(false))
        return false;
    auto stmt = refql::async::prepare(*workers, [](auto& db) { return db.prepare("SELECT 1"); }).get();
    if (!stmt)
        return false;
    bool called = false;
    auto done = stmt->schedule([](auto&) { return true; }).then([&](auto ok) { called = ok.value_or(false); });
    return done.get() && called;
}

int main()
{
    auto input = driver::parse_expression("1 + 2");
    if (!input) return 3;
    auto expression = driver::resolve_expression(*input, driver::table_definition{});
    if (!expression || !driver::render_expression(*expression)) return 3;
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
