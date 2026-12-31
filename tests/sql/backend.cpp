#include <refql/sql/ast.hpp>
#ifdef TEST_SQLITE
#include "../sqlite/check.hpp"
#include <refql/sqlite/parser.hpp>
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
#include <refql/postgres/parser.hpp>
namespace driver = refql::postgres;
#endif

namespace ast = refql::sql::ast;
using test::require;

int main()
{
#ifdef TEST_SQLITE
    auto db = require(driver::connection::open(":memory:"));
    constexpr std::string_view types[]{"INTEGER", "INTEGER", "INTEGER", "TEXT", "INTEGER"};
#else
    auto db = test::open();
    using enum driver::data_type;
    constexpr driver::data_type types[]{integer, integer, integer, text, integer};
#endif
    constexpr refql::column_metadata fields[]{
        {.name="qty", .nullable=false, .primary_key=false, .generated=false, .unique=false, .indexed=false, .reference={}},
        {"unit price", false, false, false, false, false, {}},
        {"discount", true, false, false, false, false, {}},
        {"note", false, false, false, false, false, {}},
        {"total", false, false, false, false, false, {}}
    };
    driver::table_definition table{{"ast_stock", fields, 5}, types};
    auto tx = require(db.begin_transaction());
    require(db.execute(R"(CREATE TABLE ast_stock(
        qty INTEGER NOT NULL,
        "unit price" INTEGER NOT NULL,
        discount INTEGER DEFAULT 0,
        note TEXT NOT NULL DEFAULT 'a,)''s',
        total INTEGER GENERATED ALWAYS AS
            ((qty * "unit price") /* AS (,) */ - coalesce(discount, 0)) STORED NOT NULL
    ))"));
    auto inspected = require(refql::inspect_expressions(db, "ast_stock"));
    CHECK(inspected.size() == 3 && inspected[0].column == "discount" && inspected[1].column == "note");
    CHECK(inspected[1].expression && inspected[1].context == ast::context::column_default);
    CHECK(inspected[2].expression && inspected[2].context == ast::context::generated_column);
    CHECK(!refql::inspect_expressions(db, "ast_stock' OR 1=1 --"));
    CHECK(!refql::inspect_expressions(db, ""));
    auto resolve = [&](std::string_view sql, ast::context use = ast::context::generated_column) {
        auto tree = driver::parse_expression(sql);
        CHECK(tree);
        return driver::resolve_expression(*tree, table, {use, "total"});
    };
    auto expected = resolve(R"("qty" * "unit price" - COALESCE("discount", 00))");
    auto actual = driver::resolve_expression(*inspected[2].expression, table, {ast::context::generated_column});
    CHECK(expected && actual && ast::equivalent(*expected, *actual));
    CHECK(actual->dependencies().size() == 3 && actual->dependencies()[2] == 2);
    CHECK(!actual->type(actual->tree().root()).nullable);
    CHECK(!ast::equivalent(*expected, *actual, {ast::comparison_mode::structural}));
    auto wrong = resolve(R"(qty * "unit price" + coalesce(discount,0))");
    CHECK(wrong && ast::compare(*expected, *wrong).different());
    auto sql = require(driver::render_expression(*actual));
    auto roundtrip = resolve(sql);
    CHECK(roundtrip && ast::equivalent(*actual, *roundtrip));
    require(db.execute(R"(INSERT INTO ast_stock(qty, "unit price") VALUES (2, 4))"));
    auto check_sql = "SELECT total FROM ast_stock WHERE total = " + sql;
#ifdef TEST_SQLITE
    auto statement = require(db.prepare(check_sql));
    CHECK(require(test::next(statement).integer(0)) == 8);
    require(db.execute(R"(CREATE TABLE ast_other(
        a INTEGER, "q""uote" INTEGER AS (a + length('x,)')) VIRTUAL,
        b INTEGER AS (a & 3), c INTEGER AS (a - 1)))"));
    auto other = require(refql::inspect_expressions(db, "ast_other"));
    CHECK(other.size() == 3 && other.front().expression && !other[1].expression && other.back().expression);
#else
    auto result = require(db.execute(check_sql));
    CHECK(result.row_count() == 1 && require(read_value<int>(require(result.row(0)), 0)) == 8);
#endif
    using enum ast::semantic_error_kind;
    auto bad = [&](std::string_view input, auto why, ast::context use = ast::context::generated_column) {
        auto value = resolve(input, use);
        CHECK(!value && value.error().kind == why && !ast::format(value.error()).empty());
    };
    bad("missing + qty", unknown_column);
    bad("total + qty", circular_dependency);
    bad("qty + note", incompatible_types);
    bad("qty", foreign_table_reference, ast::context::column_default);
    bad("CURRENT_TIMESTAMP", non_deterministic_expression);
    bad("SUM(qty)", forbidden_aggregate);
    bad("mystery(qty)", unsupported_function);
    bad("abs(qty, qty)", invalid_argument_count);
    bad("CAST(qty AS custom)", invalid_cast);
    bad("qty + 1", incompatible_types, ast::context::check_constraint);
    auto opaque = resolve("mystery(qty)", ast::context::standalone);
    CHECK(opaque && ast::compare(*expected, *opaque).indeterminate() && !driver::render_expression(*opaque));
    auto simple = resolve("qty");
    auto casted = resolve("CAST(qty AS INTEGER)");
    CHECK(simple && casted && !ast::equivalent(*simple, *casted));
    auto alias = resolve("CAST(qty AS int)");
    CHECK(alias && ast::equivalent(*alias, *casted));
    CHECK(!ast::equivalent(*alias, *casted, {ast::comparison_mode::structural}));
    bool equal = ast::equivalent(*simple, *casted, {ast::comparison_mode::compatible});
#ifdef TEST_SQLITE
    CHECK(!equal);
#else
    CHECK(equal);
#endif
    CHECK(!ast::equivalent(*simple, *casted, {ast::comparison_mode::compatible, ast::context::index_expression}));
    for (auto input : {"lower(trim(note))", "CASE WHEN qty > 0 THEN qty ELSE 0 END",
                       "qty BETWEEN 1 AND 3", "qty IN (1, 2, NULL)", "discount IS NOT NULL",
                       "note = 'a'') OR 1=1 --'", "CAST(discount AS INTEGER)", "NOT (qty > 0)"}) {
        auto value = resolve(input);
        CHECK(value);
        auto parsed = resolve(require(driver::render_expression(*value)));
        CHECK(parsed && ast::equivalent(*value, *parsed));
    }
    require(tx.rollback());
}
