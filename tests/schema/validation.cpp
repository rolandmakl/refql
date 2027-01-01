#include "relations.hpp"
#include "../sqlite/check.hpp"
#include "../shared/indexes.hpp"

using namespace fixtures;
using namespace refql::sqlite;
using test::require;
using issue = schema_issue_kind;

namespace {

struct item
{
    [[=refql::primary_key{}]] int id;
    [[=refql::unique{}]] std::string name;
    [[=refql::indexed{}]] std::optional<int> score;
};

bool has(const schema_report& report, issue kind, std::string_view column = {})
{
    return std::ranges::any_of(report.issues, [&](const auto& entry) {
        return entry.kind == kind && entry.column == column;
    });
}

void inspect_existing()
{
    auto db = require(connection::open(":memory:"));
    auto missing = require(validate_table<item>(db));
    CHECK(missing.table == "item" && has(missing, issue::missing_table));
    require(db.execute("CREATE TABLE item(score INTEGER, name TEXT NOT NULL, id INT NOT NULL PRIMARY KEY)"));
    require(db.execute("CREATE UNIQUE INDEX custom_name ON item(name)"));
    require(db.execute("CREATE INDEX custom_score ON item(score)"));
    require(db.execute("INSERT INTO item VALUES(NULL, 'first', 1)"));
    require(db.execute("CREATE TEMP TABLE item(unrelated INT)"));
    require(db.execute("PRAGMA query_only = ON"));
    CHECK(require(validate_table<item>(db)).valid());
    {
        auto stmt = require(db.prepare("SELECT * FROM main.item"));
        auto row = require(read_record<item>(test::next(stmt)));
        CHECK(row.id == 1 && row.name == "first" && !row.score);
    }
    require(db.close());
    CHECK(!validate_table<item>(db));
}

void inspect_drift()
{
    auto db = require(connection::open(":memory:"));
    require(db.execute("CREATE TABLE item(id INTEGER NOT NULL PRIMARY KEY, score TEXT NOT NULL, extra INT)"));
    for (auto mode : {validation_mode::exact, validation_mode::compatible}) {
        auto report = require(validate_table<item>(db, mode));
        CHECK(has(report, issue::type_mismatch, "id"));
        CHECK(has(report, issue::missing_column, "name"));
        CHECK(has(report, issue::type_mismatch, "score"));
        CHECK(has(report, issue::nullability_mismatch, "score"));
        CHECK(has(report, issue::missing_index, "score"));
    }
    require(db.execute("DROP TABLE item"));
    require(db.execute("CREATE TABLE item(id INT NOT NULL, name TEXT, score INTEGER DEFAULT 0)"));
    auto report = require(validate_table<item>(db));
    CHECK(has(report, issue::primary_key_mismatch, "id"));
    CHECK(has(report, issue::unique_mismatch, "name"));
    CHECK(has(report, issue::nullability_mismatch, "name"));
    CHECK(has(report, issue::unexpected_default, "score"));
}

void inspect_compatibility()
{
    auto db = require(connection::open(":memory:"));
    require(db.execute(R"(CREATE TABLE item(id INT NOT NULL PRIMARY KEY,
        name VARCHAR(64) NOT NULL UNIQUE, score SMALLINT, notes TEXT))"));
    require(db.execute("CREATE INDEX scores ON item(score)"));
    require(db.execute("CREATE INDEX notes_index ON item(notes)"));
    auto exact = require(validate_table<item>(db));
    CHECK(has(exact, issue::type_mismatch, "name"));
    CHECK(has(exact, issue::type_mismatch, "score"));
    CHECK(has(exact, issue::unexpected_column, "notes"));
    CHECK(has(exact, issue::unexpected_index, "notes"));
    auto compatible = [&] { return require(validate_table<item>(db, validation_mode::compatible)); };
    CHECK(compatible().valid());
    require(db.execute("CREATE UNIQUE INDEX must_be_unique ON item(score)"));
    CHECK(has(compatible(), issue::unique_mismatch, "score"));
    auto alter = require(db.prepare("ALTER TABLE item ADD COLUMN required INT NOT NULL"));
    CHECK(!require(alter.step()));
    CHECK(has(compatible(), issue::unexpected_column, "required"));
}

void inspect_unsupported()
{
    auto db = require(connection::open(":memory:"));
    require(db.execute("CREATE VIEW item AS SELECT 1 AS id"));
    CHECK(has(require(validate_table<item>(db)), issue::unsupported_definition));
    require(db.execute("DROP VIEW item"));
    require(create_table<item>(db));
    auto alter = require(db.prepare("ALTER TABLE item ADD COLUMN hidden INT AS (score + 1)"));
    CHECK(!require(alter.step()));
    require(db.execute("CREATE INDEX filtered ON item(score) WHERE score IS NOT NULL"));
    require(db.execute("CREATE INDEX expression ON item(lower(name))"));
    require(db.execute("CREATE INDEX compound ON item(id, name)"));
    require(db.execute("CREATE INDEX insensitive ON item(name COLLATE NOCASE)"));
    auto report = require(validate_table<item>(db, validation_mode::compatible));
    CHECK(has(report, issue::unsupported_definition, "hidden"));
    CHECK(std::ranges::contains(report.issues, std::string("insensitive"), &schema_issue::actual));
    for (auto index : {"filtered", "expression"})
        CHECK(!std::ranges::contains(report.issues, index, &schema_issue::actual));
}

void inspect_relationships()
{
    auto db = require(connection::open(":memory:"));
    require(create_table<group>(db));
    require(create_table<membership>(db));
    CHECK(require(validate_table<group>(db)).valid());
    CHECK(require(validate_table<membership>(db)).valid());
    require(db.execute("PRAGMA foreign_keys = OFF"));
    CHECK(has(require(validate_table<membership>(db)), issue::enforcement_disabled));
    require(db.execute("PRAGMA foreign_keys = ON"));
    require(db.execute("DROP TABLE membership"));
    require(db.execute(R"(CREATE TABLE membership(
        id INT NOT NULL PRIMARY KEY REFERENCES "group""s"("group id"),
        owner INTEGER NOT NULL,
        sponsor TEXT REFERENCES "group""s"(code) ON DELETE CASCADE ON UPDATE CASCADE))"));
    auto report = require(validate_table<membership>(db, validation_mode::compatible));
    CHECK(has(report, issue::foreign_key_mismatch, "id"));
    CHECK(has(report, issue::foreign_key_mismatch, "owner"));
    CHECK(has(report, issue::foreign_key_mismatch, "sponsor"));
}

void inspect_schema()
{
    auto db = require(connection::open(":memory:"));
    require(create_table<group>(db));
    require(create_table<membership>(db));
    require(db.execute("CREATE TABLE unrelated(a)"));
    require(db.execute("PRAGMA main.user_version = 17"));
    auto good = require(refql::validate_schema<group, membership>(db));
    CHECK(good.valid() && good.tables.size() == 2);
    CHECK(good.tables[0].table == "group\"s" && good.tables[1].table == "membership");

    require(db.execute("CREATE TABLE item(id INT NOT NULL PRIMARY KEY, name TEXT NOT NULL UNIQUE,"
                       "score INTEGER, notes TEXT)"));
    require(db.execute("CREATE INDEX scores ON item(score)"));
    require(db.execute("DROP TABLE membership"));
    require(db.execute("PRAGMA query_only = ON"));
    auto report = require(validate_schema<membership, item, group>(db));
    CHECK(!report.valid() && report.tables.size() == 3);
    CHECK(has(report.tables[0], issue::missing_table));
    CHECK(has(report.tables[1], issue::unexpected_column, "notes"));
    CHECK(report.tables[2].valid());
    CHECK(require(validate_schema<item, group>(db, validation_mode::compatible)).valid());
    CHECK(sqlite3_get_autocommit(db.handle()));
    {
        auto version = require(db.prepare("PRAGMA main.user_version"));
        CHECK(require(test::next(version).integer(0)) == 17);
    }
    require(db.close());
    CHECK(!validate_schema<item>(db));
    CHECK(report.tables[1].table == "item" && report.tables[1].issues.front().column == "notes");
}

} // namespace

int main()
{
    auto db = require(connection::open(":memory:"));
    index_tests::directional(db, schema_sql<index_tests::directional_entry>(), false);
    index_tests::run(db, schema_sql<index_tests::indexed_entry>());
    inspect_existing();
    inspect_drift();
    inspect_compatibility();
    inspect_unsupported();
    inspect_relationships();
    inspect_schema();
}
