#include "../sqlite/check.hpp"
#include "../shared/prepared_select.hpp"

int main()
{
    using test::require;
    using namespace prepared_test;
    auto db = require(refql::sqlite::connection::open(":memory:"));
    run(db);
    auto q = page(0, "");
    CHECK(!refql::prepare_select(db, q));
    setup(db);
    auto prepared = require(refql::prepare_select(db, q));
    CHECK(!db.close());
    require(db.execute("UPDATE record SET score='bad' WHERE id=2"));
    CHECK(!prepared.execute(q));
    auto stream = require(prepared.stream(q));
    CHECK(require(stream.next())->id == 1 && !stream.next());
    CHECK(require(prepared.execute(page(2, ""))).size() == 2);
    auto detached = [&] {
        auto local = require(refql::sqlite::connection::open(":memory:"));
        setup(local);
        auto handle = require(refql::prepare_select(local, q));
        return require(handle.stream(q));
    }();
    CHECK(require(detached.next())->id == 1);
    require(detached.close());
}
