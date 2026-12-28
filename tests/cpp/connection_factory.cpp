#include <refql/connection_factory.hpp>

namespace custom {

struct session
{
    bool open = true;
    refql::result<void> close()
    {
        open = false;
        return {};
    }
};

refql::session_status inspect_session(const session& db) noexcept
{
    return db.open ? refql::session_status::idle : refql::session_status::closed;
}

} // namespace custom

static_assert(!refql::connection_factory<int>);
static_assert(!refql::connection_factory<decltype([] { return custom::session{}; })>);
static_assert(!refql::connection_factory<decltype([] { return refql::result<int>{1}; })>);
static_assert(!refql::connection_factory<decltype([] { return refql::result<void>{}; })>);
static_assert(!refql::connection_factory<decltype([n = 0]() mutable {
    ++n;
    return refql::result<custom::session>{};
})>);

int main()
{
    auto factory = [] { return refql::result<custom::session>{custom::session{}}; };
    static_assert(refql::connection_factory<decltype(factory)>);
    static_assert(std::same_as<refql::factory_connection_t<decltype(factory)>, custom::session>);
    auto db = factory();
    if (!db || !refql::pool_reusable(*db) || !db->close())
        return 1;
    return refql::pool_reusable(*db) ? 1 : 0;
}
