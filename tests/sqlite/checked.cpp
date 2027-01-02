#include "check.hpp"
#include "../../src/sql/value.hpp"

namespace {
using test::require;
using refql::aggregate_input;
using refql::sqlite::connection;
using refql::sqlite::storage_class;

void compare_results(refql::sqlite::statement& specialized, refql::sqlite::statement& generic);

// Compare the generated unary checks with the original function, including
// the storage class and diagnostics that a surrounding expression observes.
void compare(connection& db, aggregate_input domain, bool divisor, std::string input)
{
    auto name = refql::sql::sqlite_check_name(domain, divisor);
    auto specialized = require(db.prepare("SELECT " + std::string(name) + "(" + input + ")"));
    auto generic = require(db.prepare("SELECT refql_checked(" + input + ","
        + std::to_string(static_cast<int>(domain)) + (divisor ? ",1)" : ",0)")));
    compare_results(specialized, generic);
}

void compare_results(refql::sqlite::statement& specialized, refql::sqlite::statement& generic)
{
    auto actual = specialized.step();
    auto expected = generic.step();
    CHECK(actual.has_value() == expected.has_value());
    if (!expected) {
        CHECK(actual.error().extended_code == expected.error().extended_code);
        CHECK(actual.error().message == expected.error().message);
        return;
    }
    CHECK(*actual && *expected);
    auto type = require((**expected).column_type(0));
    CHECK(require((**actual).column_type(0)) == type);
    switch (type) {
    case storage_class::integer: CHECK(require((**actual).integer(0)) == require((**expected).integer(0))); break;
    case storage_class::real: CHECK(require((**actual).real(0)) == require((**expected).real(0))); break;
    case storage_class::text: CHECK(require((**actual).text(0)) == require((**expected).text(0))); break;
    case storage_class::null: break;
    default: CHECK(false);
    }
}

// Use the original kind check as the reference for each integer width.
// Compare both SQLite storage and the native error on rejected tokens.
void json_checks(connection& db)
{
    namespace sql = refql::sql;
    using enum aggregate_input;
    using support = sql::sqlite_json_support;
    using op = sql::ast::value_operation;
    sql::json_steps path;
    path.add("'v'",false,false);
    auto render = [&](auto type, auto features) {
        return sql::json_read(op::json_value, type, false, false, path, {}, "doc", features);
    };
    CHECK(render(i32,support::legacy).find(" -> ") == std::string::npos);
    CHECK(render(text,support::arrow).find("jsonb_extract") == std::string::npos);
    CHECK(render(text,support::binary).find("jsonb_extract") != std::string::npos);
    if (sqlite3_libversion_number() < 3038000) return;
    auto features = sqlite3_libversion_number() >= 3045000 ? support::binary : support::arrow;
    for (auto token : {"true", "false"}) {
        auto from = std::string(" FROM (SELECT '{\"v\":") + token + "}' AS doc, 0 AS \"true\", 1 AS \"false\")";
        auto fast = require(db.prepare("SELECT " + render(boolean, features) + from));
        auto reference = require(db.prepare("SELECT json_extract(doc,'$.v')" + from));
        compare_results(fast, reference);
    }
    for (auto domain : {i8,u8,i16,u16,i32,u32,i64,u64,text}) {
        if (!sql::sqlite_json_check(domain,features)) continue;
        auto type = std::string(sql::sqlite_check_name(domain));
        auto candidate = render(domain,features);
        auto reference = type + "(" + render(domain,support::legacy) + ")";
        for (auto token : {"null","true","false","0","-0","1","-1","127","128","255","256",
                "-129","32767","32768","65535","65536","-2147483648","2147483648","4294967295",
                "4294967296","9223372036854775807","9223372036854775808","-9223372036854775808",
                "-9223372036854775809","1.0","1.5","1e3","1e-3","\"42\"","\"null\"","\"\"","[]","{}"}) {
            auto from = std::string(" FROM (SELECT '{\"v\":") + token + "}' AS doc)";
            auto fast = require(db.prepare("SELECT " + candidate + from));
            auto old = require(db.prepare("SELECT " + reference + from));
            compare_results(fast,old);
        }
    }
    require(db.execute("CREATE VIEW indirect_json AS SELECT refql_json_i32('42')"));
    CHECK(!db.prepare("SELECT * FROM indirect_json"));
}
} // namespace

int main()
{
    using enum aggregate_input;
    auto db = require(connection::open(":memory:"));
    for (auto domain : {i8, u8, i16, u16, i32, u32, i64, u64, real32, real64, boolean, text}) {
        for (auto input : {"NULL", "0", "1", "2", "-1", "-129", "-128", "127", "128", "255", "256",
                           "-32769", "-32768", "32767", "32768", "65535", "65536",
                           "-2147483649", "-2147483648", "2147483647", "2147483648", "4294967295",
                           "4294967296", "-9223372036854775808", "9223372036854775807", "9223372036854775808",
                           "-0.0", "0.5", "0.1", "1e40", "1e999", "'42'", "'a' || char(0) || 'b'", "x'31'"}) {
            compare(db, domain, false, input);
            if (domain <= real64) compare(db, domain, true, input);
        }
    }
    json_checks(db);
    require(db.execute("CREATE VIEW indirect AS SELECT refql_i32(1)"));
    CHECK(!db.prepare("SELECT * FROM indirect"));
}
