#include "relations.hpp"
#include "../sqlite/check.hpp"

using namespace refql::sqlite;
using namespace fixtures;
using test::require;
using test::next;

struct tree
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^tree::id, refql::referential_action::cascade}]]
    std::optional<int> parent;
};

struct bookmark
{
    [[=refql::foreign_key{.target = ^^tree::id,
                           .on_delete = refql::referential_action::set_default,
                           .on_update = refql::referential_action::restrict}]]
    std::optional<int> node;
};

static_assert(refql::entity_descriptor<membership>::columns[1].reference->table == "group\"s");
static_assert(refql::entity_descriptor<membership>::columns[1].reference->column == "group id");

int main()
{
    auto db = require(connection::open(":memory:"));
    auto other = require(connection::open(":memory:"));
    for (auto* connection : {&db, &other}) {
        auto check = require(connection->prepare("PRAGMA foreign_keys"));
        CHECK(require(next(check).integer(0)) == 1);
    }
    require(create_table<group>(db));
    require(create_table<membership>(db));
    auto orphan = db.execute("INSERT INTO membership VALUES(1, 42, NULL)");
    CHECK(!orphan && orphan.error().extended_code == SQLITE_CONSTRAINT_FOREIGNKEY);
    require(db.execute(R"(INSERT INTO "group""s" VALUES(1,'alpha',0), (2,'beta',0))"));
    require(db.execute("INSERT INTO membership VALUES(1,1,'beta'),(2,2,NULL)"));
    CHECK(!db.execute(R"(DELETE FROM "group""s" WHERE "group id" = 1)"));
    require(db.execute(R"(UPDATE "group""s" SET code = 'new' WHERE code = 'beta')"));
    auto sponsor = [&] {
        auto query = require(db.prepare("SELECT sponsor FROM membership WHERE id = 1"));
        return require(read_value<std::optional<std::string>>(next(query), 0));
    };
    CHECK(sponsor() == "new");
    require(db.execute("DELETE FROM membership WHERE id = 2"));
    require(db.execute(R"(DELETE FROM "group""s" WHERE code = 'new')"));
    CHECK(!sponsor());

    require(create_table<tree>(db));
    require(create_table<bookmark>(db));
    CHECK(require(validate_table<bookmark>(db)).valid());
    require(db.execute("INSERT INTO tree VALUES(1,NULL),(2,1)"));
    require(db.execute("INSERT INTO bookmark VALUES(2)"));
    CHECK(!db.execute("UPDATE tree SET id = 3 WHERE id = 2"));
    require(db.execute("DELETE FROM tree WHERE id = 1"));
    auto node = require(db.prepare("SELECT node FROM bookmark"));
    CHECK(!require(read_value<std::optional<int>>(next(node), 0)));
    auto remaining = require(db.prepare("SELECT count(*) FROM tree"));
    CHECK(require(next(remaining).integer(0)) == 0);
}
