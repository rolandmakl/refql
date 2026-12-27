#include "check.hpp"

using namespace refql::sqlite;
using test::require;

int main()
{
    auto db = require(connection::open(":memory:"));
    auto echo = [](function_args args) -> refql::result<sql_value> { return args.front(); };
    CHECK(!create_function(db, "ReFqL_checked", echo));
    require(create_function(db, "echo", echo, {.arity = 1, .deterministic = true}));
    require(create_function(db, "fail", [](function_args) -> refql::result<sql_value> { throw 42; }));
    {
        auto stmt = require(db.prepare("SELECT echo(NULL), echo(?), echo(x''), echo(2.5), echo(41)"));
        require(stmt.bind(1, std::string_view("a\0b", 3)));
        auto row = test::next(stmt);
        CHECK(require(row.is_null(0)) && require(row.text(1)).size() == 3 && require(row.blob(2)).empty());
        CHECK(require(row.real(3)) == 2.5 && require(row.integer(4)) == 41);
    }
    CHECK(!require(db.prepare("SELECT fail()")).step());
    require(db.execute("CREATE VIEW indirect AS SELECT echo(1)"));
    CHECK(!db.prepare("SELECT * FROM indirect"));

    auto add = [](std::int64_t& total, function_args args) -> refql::result<void> {
        if (auto n = std::get_if<std::int64_t>(&args[0])) {
            total += *n;
            return {};
        }
        return codec_error("expected integer");
    };
    auto remove = [](std::int64_t& total, function_args args) -> refql::result<void> {
        total -= std::get<std::int64_t>(args[0]);
        return {};
    };
    auto value = [](std::int64_t n) { return sql_value{n}; };
    require(create_aggregate<std::int64_t>(db, "total_i", add, value, {.arity = 1}));
    require(create_window_function<std::int64_t>(db, "moving_i", add, remove, value, {.arity = 1}));
    require(db.execute("CREATE TABLE t(n INTEGER)"));
    {
        auto stmt = require(db.prepare("SELECT total_i(n) FROM t"));
        CHECK(require(test::next(stmt).integer(0)) == 0);
    }
    require(db.execute("INSERT INTO t VALUES (1), (2), (3)"));
    {
        auto stmt = require(db.prepare("SELECT moving_i(n) OVER (ORDER BY n ROWS 1 PRECEDING) FROM t"));
        for (auto expected : {1, 3, 5})
            CHECK(require(test::next(stmt).integer(0)) == expected);
        CHECK(!require(stmt.step()));
    }
    {
        auto stmt = require(db.prepare("SELECT total_i(n) FROM t GROUP BY n%2 ORDER BY n%2"));
        CHECK(require(test::next(stmt).integer(0)) == 2);
        CHECK(require(test::next(stmt).integer(0)) == 4);
    }
    CHECK(!require(db.prepare("SELECT total_i('bad')")).step());
    require(create_collation(db, "reverse", [](std::string_view a, std::string_view b) noexcept {
        return b.compare(a);
    }));
    auto stmt = require(db.prepare("SELECT 'a' COLLATE reverse > 'b'"));
    CHECK(require(test::next(stmt).integer(0)) == 1);
}
