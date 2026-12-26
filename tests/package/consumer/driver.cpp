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
    return !db || !db->execute("CREATE TABLE example (id INTEGER)");
#else
    return refql::postgres::client_version() < 170000;
#endif
}
