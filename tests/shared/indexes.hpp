#ifndef REFQL_TEST_INDEXES_H
#define REFQL_TEST_INDEXES_H

#include <refql/schema.hpp>

namespace index_tests {

struct [[=refql::composite_index{"group\"id", "id"},
         =refql::composite_index{"label", "group\"id", "id"}]] indexed_entry
{
    [[=refql::primary_key{}]] int id;
    [[=refql::transient{}]] int cache;
    [[=refql::column{"group\"id"}]] int group;
    [[=refql::indexed{}]] std::optional<std::string> label;
};

struct [[=refql::composite_index{refql::desc("rank"), refql::asc("id")},
         =refql::composite_index{refql::asc("rank"), refql::desc("id")}]] directional_entry
{
    [[=refql::primary_key{}]] int id;
    std::optional<int> rank;
};

constexpr auto indexes = refql::entity_descriptor<indexed_entry>::metadata.composite_indexes;
static_assert(indexes.size() == 2);
static_assert(std::ranges::equal(indexes[0].columns, std::array{1, 0}));
static_assert(std::ranges::equal(indexes[1].columns, std::array{2, 1, 0}));

void directional(auto& db, const std::vector<std::string>& ddl, bool postgres)
{
    using test::require;
    using issue = refql::schema_issue_kind;
    CHECK(ddl.size() == 3);
    CHECK(ddl[1].ends_with(postgres ? R"(("rank" DESC NULLS LAST, "id" ASC))" : R"(("rank" DESC, "id" ASC))"));
    CHECK(ddl[2].ends_with(postgres ? R"(("rank" ASC NULLS FIRST, "id" DESC))" : R"(("rank" ASC, "id" DESC))"));
    require(refql::create_table<directional_entry>(db));
    CHECK(require(refql::validate_table<directional_entry>(db)).valid());
    require(db.execute("DROP TABLE directional_entry"));
    require(db.execute(ddl[0]));
    require(db.execute(ddl[2]));
    require(db.execute("CREATE INDEX wrong ON directional_entry(rank ASC, id ASC)"));
    auto missing = [&] {
        auto report = require(refql::validate_table<directional_entry>(db, refql::validation_mode::compatible));
        return std::ranges::count(report.issues, issue::missing_index, &refql::schema_issue::kind);
    };
    CHECK(missing() == 1);
    if (postgres) {
        require(db.execute("CREATE INDEX wrong_nulls ON directional_entry(rank DESC NULLS FIRST, id ASC)"));
        CHECK(missing() == 1);
    }
    require(db.execute(ddl[1]));
    CHECK(missing() == 0);
    require(db.execute("DROP TABLE directional_entry"));
}

void run(auto& db, const std::vector<std::string>& ddl)
{
    using test::require;
    using issue = refql::schema_issue_kind;
    using mode = refql::validation_mode;
    auto inspect = [&](mode policy = mode::exact) {
        return require(refql::validate_table<indexed_entry>(db, policy));
    };
    CHECK(ddl.size() == 4);
    CHECK(ddl[2].ends_with(R"(("group""id", "id"))"));
    CHECK(ddl[3].ends_with(R"(("label", "group""id", "id"))"));
    require(refql::create_table<indexed_entry>(db));
    CHECK(inspect().valid());
    require(db.execute("DROP TABLE indexed_entry"));
    require(db.execute(ddl[0]));
    require(db.execute(ddl[1]));
    require(db.execute(ddl[3]));
    require(db.execute(R"(CREATE INDEX reversed ON indexed_entry(id, "group""id"))"));
    auto report = inspect();
    CHECK(std::ranges::count(report.issues, issue::missing_index, &refql::schema_issue::kind) == 1);
    CHECK(std::ranges::count(report.issues, issue::unexpected_index, &refql::schema_issue::kind) == 1);
    CHECK(!inspect(mode::compatible).valid());
    require(db.execute(R"(CREATE INDEX custom ON indexed_entry("group""id", id))"));
    CHECK(inspect(mode::compatible).valid());
    require(db.execute("DROP INDEX reversed"));
    CHECK(inspect().valid());
    require(db.execute(R"(CREATE INDEX extra ON indexed_entry("group""id", id))"));
    CHECK(!inspect().valid());
    CHECK(inspect(mode::compatible).valid());
    require(db.execute("CREATE INDEX desc_idx ON indexed_entry(id, label DESC)"));
    require(db.execute("CREATE UNIQUE INDEX unique_idx ON indexed_entry(id, label)"));
    CHECK(std::ranges::count(inspect(mode::compatible).issues, issue::unsupported_definition,
                             &refql::schema_issue::kind) == 1);
}

} // namespace index_tests

#endif // REFQL_TEST_INDEXES_H
