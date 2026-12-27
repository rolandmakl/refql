#include "../sqlite/check.hpp"
#include <refql/query.hpp>

using test::require;
namespace sql = refql::sqlite;

struct [[=refql::table{"store"}]] document
{
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"part"}]] std::vector<std::byte> bytes;
};

template<class Field>
concept blob_field = requires(sql::connection& db, Field field) { sql::open_blob(db, field, 1); };

constexpr auto id = refql::field<^^document::id>;
constexpr auto data = refql::field<^^document::bytes>;
static_assert(blob_field<decltype(data)> && !blob_field<decltype(id)>);

int main()
{
    auto db = require(sql::connection::open(":memory:"));
    require(db.execute("CREATE TABLE store(id INTEGER PRIMARY KEY, part BLOB)"));
    require(db.execute("INSERT INTO store VALUES (1, zeroblob(64))"));
    CHECK(require(sql::open_blob(db, data, 1)).size() == 64);
    auto q = refql::select<document>().where(id == 1);
    CHECK(!require(sql::explain_query_plan(db, q)).empty());
    auto dynamic = q.dynamic();
    CHECK(!require(sql::explain_query_plan(db, dynamic.project(id + 1))).empty());
    constexpr auto source = refql::cte<document>;
    auto compound = refql::with(source.as(q), refql::select(source).where(source.column<^^document::id>() > 0).project(source.column<^^document::id>()));
    CHECK(!require(sql::explain_query_plan(db, compound)).empty());
    CHECK(!sql::explain_query_plan(db, q.limit(-1)));
}
