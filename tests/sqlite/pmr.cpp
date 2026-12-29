#include <refql/sqlite/pmr.hpp>
#include <refql/sqlite/pmr.hpp>
#include "check.hpp"
#include "../shared/pmr_codec.hpp"

using namespace refql::sqlite;
using test::require;
static_assert(codable<pmr_tests::text> && codable<std::optional<pmr_tests::bytes>>);
static_assert(!codable<std::optional<std::optional<pmr_tests::text>>>);

int main()
{
    auto db = require(connection::open(":memory:"));
    auto stmt = require(db.prepare("SELECT ?, ?, ?, ?, ?, ?, ?"));
    pmr_tests::bind(stmt);
    require(bind_value(stmt, 7, std::pmr::string("a\0b", 3)));
    auto row = test::next(stmt);
    bench::counting_resource resource;
    auto copy = require(read_value<pmr_tests::text>(row, 6, resource));
    CHECK(copy.size() == 3 && copy[1] == '\0');
    auto sub = require(db.prepare("SELECT ?, ?, ?, ?, ?, ?"));
    pmr_tests::bind(sub);
    pmr_tests::check(test::next(sub));
    require(stmt.finalize());
    CHECK(!read_value<pmr_tests::text>(row, 0, resource));
    CHECK(copy[2] == 'b');
}
