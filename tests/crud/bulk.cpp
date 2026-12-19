#include "../sqlite/check.hpp"
#include "../shared/bulk.hpp"

struct checked_value
{
    [[=refql::primary_key{}]] int key;
    std::uint64_t number;
};

template<class R>
concept bulk_input = requires(refql::sqlite::connection& db, R& rows) { refql::insert_many(db, rows); };

struct keyless { int value; };
static_assert(!bulk_input<std::vector<keyless>>);
static_assert(bulk_input<std::span<const checked_value>>);

int main()
{
    using test::require;
    auto db = require(refql::sqlite::connection::open(":memory:"));
    bulk::run(db);
    require(refql::create_table<checked_value>(db));
    auto batch = require(refql::prepare_insert_many<checked_value>(db, 2));
    checked_value data[] = {{1, 42}, {2, UINT64_MAX}};
    auto failed = batch.execute(data);
    CHECK(!failed && failed.error().message.contains("number"));
    CHECK(require(refql::list<checked_value>(db)).empty());
    data[1].number = 123;
    CHECK(require(batch.execute(data)) == std::vector<int>({1, 2}));
    require(refql::create_table<bulk::item>(db));
    std::vector<bulk::item> values{{{}, 0, 1, "a"}, {4, 0, 2, "b"}, {{}, 0, 3, "c"}};
    sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, 2);
    CHECK(!refql::insert_many(db, values));
    sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, 6);
    CHECK(require(refql::insert_many(db, values)) == std::vector<int>({1, 2, 3}));
    require(db.execute(R"(CREATE TRIGGER skip BEFORE INSERT ON "bulk test"
        WHEN NEW.name = 'skip' BEGIN SELECT RAISE(IGNORE); END)"));
    values[0].id = 4;
    values[1].name = "skip";
    CHECK(!refql::insert_many(db, std::span(values).first(2)));
    CHECK(require(refql::find<bulk::item>(db, 4)));
}
