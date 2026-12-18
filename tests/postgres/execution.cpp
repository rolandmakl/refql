#include "check.hpp"

using namespace refql::postgres;
using test::require;

int main()
{
    auto db = test::open();
    require(db.execute("CREATE TEMP TABLE entry(name text PRIMARY KEY, note text)"));
    parameter_list values;
    CHECK(!values.bind(2, 25, "missing first"));
    require(values.bind(1, 25, "a' OR true --"));
    require(values.bind(2, 25, std::nullopt));
    {
        auto stmt = require(db.prepare("INSERT INTO entry VALUES($1,$2) RETURNING name,note"));
        CHECK(!db.close() && !stmt.execute());
        auto tx = require(db.begin_transaction());
        CHECK(!db.begin_transaction());
        auto inserted = require(stmt.execute(values));
        CHECK(require(inserted.affected_rows()) == 1);
        auto row = require(inserted.row(0));
        CHECK(require(row.value(0, 25)) == "a' OR true --" && require(row.is_null(1)));
        auto duplicate = stmt.execute(values);
        CHECK(!duplicate && duplicate.error().sqlstate == "23505");
        CHECK(!tx.commit() && tx.active());
        require(tx.rollback());
        require(stmt.close());
        CHECK(!stmt.execute(values));
    }
    {
        auto tx = require(db.begin_transaction());
        require(db.execute("INSERT INTO entry VALUES($1,$2)", values));
    }
    CHECK(require(db.execute("SELECT * FROM entry")).row_count() == 0);
    auto tx = require(db.begin_transaction());
    require(db.execute("INSERT INTO entry VALUES($1,$2)", values));
    require(tx.commit());
    CHECK(require(db.execute("SELECT * FROM entry")).row_count() == 1);
    require(db.close());
}
