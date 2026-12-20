#include <refql/crud.hpp>
#include <refql/sqlite.hpp>

using refql::sqlite::connection;
using refql::sqlite::rowid_keys;

struct generated
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
};

struct supplied
{
    [[=refql::primary_key{}]] std::int64_t id;
};

struct extra { using policy_category = extra; };

void supplied_keys(connection& db)
{
    refql::insert_many(db, std::vector<supplied>{}, rowid_keys{});
}

void prepared_supplied(connection& db)
{
    refql::prepare_insert_many<supplied>(db, 1, refql::policy_set{rowid_keys{}});
}

void count_only(connection& db)
{
    refql::insert_many(db, std::vector<generated>{}, refql::without_keys | rowid_keys{});
}

void unsupported_modifier(connection& db)
{
    refql::prepare_insert_many<generated>(db, 1, rowid_keys{} | extra{});
}
