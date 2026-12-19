#include "check.hpp"
#include "../../src/postgres/state.hpp"
#include <libpq-fe.h>

using namespace refql::postgres;
using test::require;

namespace {

void buffered_types(connection& db)
{
    auto statement = require(db.prepare(
        "SELECT i, CASE WHEN i > 1 THEN i::text END FROM generate_series(1, $1::int) i ORDER BY i"));
    auto execute = [&](int count) {
        parameter_list params;
        require(bind_value(params, 1, count));
        return require(statement.execute(params));
    };
    for (int count : {15, 16, 64}) {
        auto data = execute(count);
        auto first = require(data.row(0));
        auto last = require(data.row(count - 1));
        CHECK(require(first.column_type(0)) == 23 && require(first.column_type(1)) == 25);
        CHECK(!first.column_type(-1) && !first.column_type(2));
        CHECK(!first.value(-1, 23) && !last.nullable_value(2, 25));
        CHECK(!first.value(1, 25) && !require(first.nullable_value(1, 25)));
        CHECK(!first.nullable_value(1, 23) && !last.value(1, 23));
        CHECK(require(last.value(1, 25)) == std::to_string(count));
        CHECK(require(read_value<int>(last, 0)) == count);
    }

    auto expired = [&] {
        auto data = execute(32);
        auto original = require(data.row(7));
        auto copy = original;
        auto moved = std::move(data);
        auto other = require(db.execute("SELECT 'text'::text FROM generate_series(1, 32)"));
        auto replaced = require(other.row(0));
        CHECK(require(replaced.column_type(0)) == 25);
        other = std::move(moved);
        CHECK(!replaced.column_type(0) && !replaced.value(0, 25));
        CHECK(require(copy.column_type(0)) == 23 && require(copy.value(1, 25)) == "8");
        CHECK(require(read_value<int>(original, 0)) == 8);
        return copy;
    }();
    CHECK(!expired.column_type(0) && !expired.value(0, 23) && !expired.nullable_value(1, 25));

    // The public execution paths request binary results. Exercise the
    // driver's format check with a text result from libpq directly.
    detail::connection_state state;
    auto text = require(state.receive(PQexec(db.handle(), "SELECT i FROM generate_series(1, 32) i"), "test"));
    auto row = require(text.row(0));
    CHECK(require(row.column_type(0)) == 23 && !row.value(0, 23) && !row.nullable_value(0, 23));
}

} // namespace

int main()
{
    static_assert(!std::copy_constructible<connection> && !std::copy_constructible<result_buffer>);
    auto db = test::open();
    std::cout << "libpq " << client_version() << ", server " << PQserverVersion(db.handle()) << '\n';
    CHECK(PQserverVersion(db.handle()) / 10000 == 17);
    CHECK(!connection::open("unknown_refql_option=value"));
    CHECK(!db.execute("SELECT 1; SELECT 2"));
    auto error = db.execute("SELECT 1/0");
    CHECK(!error && error.error().sqlstate == "22012");
    buffered_types(db);
    auto row = [&] {
        auto data = require(db.execute("SELECT 'Ada'::text AS name, NULL::int, ''::text"));
        auto view = require(data.row(0));
        CHECK(data.row_count() == 1 && data.column_count() == 3);
        CHECK(!data.row(1) && !data.row(-1) && !view.column_name(3));
        CHECK(!view.value(-1, 25) && !view.value(3, 25));
        CHECK(!view.nullable_value(-1, 25) && !view.nullable_value(3, 25));
        CHECK(require(view.is_null(1)) && !view.value(1, 23));
        CHECK(!require(view.nullable_value(1, 23)) && !view.nullable_value(1, 25));
        CHECK(require(view.value(2, 25)).empty());
        CHECK(require(view.nullable_value(2, 25)) == std::string_view{});
        CHECK(require(view.column_name(0)) == "name" && !view.value(0, 23));
        CHECK(require(view.nullable_value(0, 25)) == "Ada" && !view.nullable_value(0, 23));
        auto moved = std::move(data);
        require(db.close());
        CHECK(require(view.value(0, 25)) == "Ada" && !db.execute("SELECT 1"));
        return view;
    }();
    CHECK(!row.column_count() && !row.value(0, 25) && !row.nullable_value(0, 25));
}
