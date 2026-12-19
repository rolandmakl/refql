#ifdef DB_sqlite
#include <refql/sqlite.hpp>
namespace backend = refql::sqlite;
#else
#include <refql/postgres.hpp>
namespace backend = refql::postgres;
#endif

#ifndef PROBE_driver
#if defined(PROBE_typed) || defined(PROBE_dynamic) || defined(PROBE_grouped)
#include <refql/query.hpp>
#elif defined(PROBE_crud)
#include <refql/crud.hpp>
#endif

struct team
{
    [[=refql::primary_key{}]] int id;
};

struct reading
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^team::id}]] int category;
    std::string label;
    std::optional<int> score;
    double amount;
#if WIDTH >= 20
    int f05, f06, f07, f08, f09, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19;
#endif
#if WIDTH == 100
    int f20, f21, f22, f23, f24, f25, f26, f27, f28, f29;
    int f30, f31, f32, f33, f34, f35, f36, f37, f38, f39;
    int f40, f41, f42, f43, f44, f45, f46, f47, f48, f49;
    int f50, f51, f52, f53, f54, f55, f56, f57, f58, f59;
    int f60, f61, f62, f63, f64, f65, f66, f67, f68, f69;
    int f70, f71, f72, f73, f74, f75, f76, f77, f78, f79;
    int f80, f81, f82, f83, f84, f85, f86, f87, f88, f89;
    int f90, f91, f92, f93, f94, f95, f96, f97, f98, f99;
#endif
};
static_assert(refql::entity_descriptor<reading>::columns.size() == WIDTH);
#endif

// Compile and link only. main references this symbol without executing it.
int probe(const char* options)
{
    auto db = backend::connection::open(options);
    if (!db)
        return 1;
#if defined(PROBE_driver)
    return !db->prepare("SELECT 1");
#elif defined(PROBE_metadata)
    return !refql::create_table<reading>(*db);
#elif defined(PROBE_mapping)
    reading row{};
#ifdef DB_sqlite
    auto stmt = db->prepare("SELECT * FROM reading");
    if (!stmt)
        return 1;
    auto data = stmt->step();
    if (!data || !*data || !read_record<reading>(**data))
        return 1;
    std::string sql = "INSERT INTO reading VALUES (?";
    for (int i = 1; i < WIDTH; ++i)
        sql += ", ?";
    auto insert = db->prepare(sql + ")");
    return !insert || !bind_record(*insert, row);
#else
    auto data = db->execute("SELECT * FROM reading");
    if (!data || !data->row_count() || !read_record<reading>(*data->row(0)))
        return 1;
    backend::parameter_list params;
    return !bind_record(params, row);
#endif
#elif defined(PROBE_crud)
    return !refql::insert(*db, reading{}) || !refql::find<reading>(*db, 1)
        || !refql::update(*db, reading{}) || !refql::erase<reading>(*db, 1);
#elif defined(PROBE_typed)
    return !refql::execute(*db, refql::select<reading>().where(refql::field<^^reading::id> > 1));
#elif defined(PROBE_dynamic)
    auto query = refql::dynamic_select<reading>();
    auto column = query.resolve("id");
    if (!column)
        return 1;
    auto filter = column->greater(1);
    return !filter || !refql::execute(*db, query.where(*filter));
#else
    constexpr auto category = refql::field<^^reading::category>;
    return !refql::execute(*db, refql::select<reading>().inner_join(refql::source<team>, category).group_by(category)
        .having(refql::count() > 1).project(category, refql::sum(refql::field<^^reading::score>)));
#endif
}
