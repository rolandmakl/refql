#include <refql/sqlite/schema.hpp>

#include "../sqlite/check.hpp"

using namespace refql::sqlite;
using test::require;
using test::next;

namespace {

struct [[=refql::table{"people"}]] person
{
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"full name"}, =refql::not_null{}]] std::string name;
    [[=refql::transient{}]] std::string_view scratch = "default";
    [[=refql::unique{}]] std::string email;
    [[=refql::indexed{}]] std::optional<int> age;
};

struct reading
{
    std::chrono::sys_seconds time;
    [[=refql::indexed{}]] bool valid;
    double value;
    std::vector<std::byte> bytes;
    [[=refql::unique{}]] std::optional<std::string> tag;
};

struct [[=refql::table{"select\"; DROP TABLE people; --"}]] quoted
{
    [[=refql::primary_key{}]] std::string key;
    [[=refql::column{"from\"here"}, =refql::indexed{}]] int value;
};

static_assert(mappable_record<person>);
static_assert(refql::record_descriptor<person>::names.size() == 5);
static_assert(refql::entity_descriptor<person>::table_name == "people");
static_assert(refql::entity_descriptor<person>::names[1] == "full name");
static_assert(refql::entity_descriptor<person>::names.size() == 4);
static_assert(refql::entity_descriptor<person>::columns[3].nullable);
static_assert(refql::entity_descriptor<reading>::table_name == "reading");

int table_count(connection& db)
{
    auto query = require(db.prepare("SELECT count(*) FROM sqlite_schema WHERE type = 'table'"));
    return require(read_value<int>(next(query), 0));
}

void inspect_schema(connection& db)
{
    const auto ddl = schema_sql<person>();
    CHECK(ddl.size() == 2 && table_count(db) == 0);
    require(create_table<person>(db));
    auto info = require(db.prepare(
        R"(SELECT name, type, "notnull", pk FROM pragma_table_info('people') ORDER BY cid)"));
    auto check_column = [&](std::string_view name, std::string_view type, bool required, bool key) {
        auto row = next(info);
        CHECK(require(row.text(0)) == name);
        CHECK(require(row.text(1)) == type);
        CHECK(require(read_value<bool>(row, 2)) == required);
        CHECK(require(read_value<bool>(row, 3)) == key);
    };
    check_column("id", "INT", true, true);
    check_column("full name", "TEXT", true, false);
    check_column("email", "TEXT", true, false);
    check_column("age", "INTEGER", false, false);
    CHECK(!require(info.step()));

    auto indexes = require(db.prepare(
        R"(SELECT i."unique", c.name FROM pragma_index_list('people') i
           JOIN pragma_index_info(i.name) c WHERE i.origin = 'c')"));
    auto row = next(indexes);
    CHECK(!require(read_value<bool>(row, 0)));
    CHECK(require(row.text(1)) == "age");
    CHECK(!require(indexes.step()));
}

void check_mapping(connection& db)
{
    auto insert = require(db.prepare("INSERT INTO people VALUES (?, ?, ?, ?)"));
    person input{7, "Ada", "local only", "ada@example.org", std::nullopt};
    require(bind_record(insert, input));
    require(insert.execute());
    CHECK(!create_table<person>(db)); // Existing table must be preserved.

    auto query = require(db.prepare(R"(SELECT age, "full name", email, id FROM people)"));
    auto output = require(read_record<person>(next(query)));
    CHECK(output.id == 7 && output.name == "Ada" && output.email == input.email);
    CHECK(!output.age && output.scratch == "default");
    auto wrong = require(db.prepare(R"(SELECT id, "full name" AS name, email, age FROM people)"));
    CHECK(!read_record<person>(next(wrong)));

    auto violation = [&](std::string_view sql, int code) {
        auto result = db.execute(sql);
        CHECK(!result && result.error().extended_code == code);
    };
    violation("INSERT INTO people VALUES (7, 'B', 'b', 1)", SQLITE_CONSTRAINT_PRIMARYKEY);
    violation("INSERT INTO people VALUES (8, 'B', 'ada@example.org', 1)", SQLITE_CONSTRAINT_UNIQUE);
    violation("INSERT INTO people VALUES (8, NULL, 'b', 1)", SQLITE_CONSTRAINT_NOTNULL);
    violation("INSERT INTO people VALUES (NULL, 'B', 'b', 1)", SQLITE_CONSTRAINT_NOTNULL);
}

void check_other_types(connection& db)
{
    require(create_table<reading>(db));
    auto info = require(db.prepare("SELECT type FROM pragma_table_info('reading') ORDER BY cid"));
    for (auto type : {"INTEGER", "INTEGER", "REAL", "BLOB", "TEXT"})
        CHECK(require(next(info).text(0)) == type);
    CHECK(!require(info.step()));
    require(db.execute("INSERT INTO reading VALUES (0, 1, 1.0, x'', NULL), (1, 1, 2.0, x'', NULL)"));

    require(create_table<quoted>(db));
    CHECK(require(validate_table<quoted>(db)).valid());
    auto insert = require(db.prepare(R"(INSERT INTO "select""; DROP TABLE people; --" VALUES (?, ?))"));
    require(bind_record(insert, quoted{"a", 19}));
    require(insert.execute());
    auto query = require(db.prepare(R"(SELECT * FROM "select""; DROP TABLE people; --")"));
    CHECK(require(read_record<quoted>(next(query))).value == 19);
    CHECK(table_count(db) == 3);
}

void check_explicit_transaction()
{
    auto db = require(connection::open(":memory:"));
    require(db.execute("CREATE TABLE other(id INT)"));
    require(db.execute("CREATE INDEX refql_6_people_age ON other(id)"));
    auto tx = require(db.begin_transaction());
    auto conflict = create_table<person>(db);
    CHECK(!conflict && tx.active());
    CHECK(table_count(db) == 2);
    require(tx.rollback());
    CHECK(table_count(db) == 1);
}

} // namespace

int main()
{
    auto db = require(connection::open(":memory:"));
    inspect_schema(db);
    check_mapping(db);
    check_other_types(db);
    check_explicit_transaction();
}
