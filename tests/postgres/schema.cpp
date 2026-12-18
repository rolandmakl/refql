#include "check.hpp"

using namespace refql::postgres;
using test::require;

struct [[=refql::table{"M10 items"}]] item
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    [[=refql::column{"or\"der"}, =refql::unique{}]] std::string title;
    [[=refql::indexed{}]] std::optional<bool> active;
    std::chrono::sys_seconds created;
    std::vector<std::byte> data;
};

int main()
{
    auto db = test::open();
    auto tx = require(db.begin_transaction());
    CHECK(schema_sql<item>().size() == 2);
    require(refql::create_table<item>(db));
    CHECK(require(refql::validate_table<item>(db)).valid());
    auto data = require(db.execute(R"(INSERT INTO public."M10 items" ("or""der",created,data)
        VALUES ('test', '2000-01-01 UTC', '') RETURNING *)"));
    auto value = require(read_record<item>(require(data.row(0))));
    CHECK(value.id == 1 && !value.active && value.title == "test");
    auto duplicate = refql::create_table<item>(db);
    CHECK(!duplicate && duplicate.error().sqlstate == "42P07");
    require(tx.rollback());
}
