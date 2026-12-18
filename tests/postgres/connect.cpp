#include "check.hpp"
#include <libpq-fe.h>

using namespace refql::postgres;
using test::require;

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
    auto row = [&] {
        auto data = require(db.execute("SELECT 'Ada'::text AS name, NULL::int"));
        auto view = require(data.row(0));
        CHECK(data.row_count() == 1 && data.column_count() == 2);
        CHECK(!data.row(1) && !data.row(-1) && !view.column_name(2));
        CHECK(require(view.is_null(1)) && !view.value(1, 23));
        CHECK(require(view.column_name(0)) == "name" && !view.value(0, 23));
        auto moved = std::move(data);
        require(db.close());
        CHECK(require(view.value(0, 25)) == "Ada" && !db.execute("SELECT 1"));
        return view;
    }();
    CHECK(!row.column_count() && !row.value(0, 25));
}
