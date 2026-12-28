#include "check.hpp"
#include "../shared/composite.hpp"

int main()
{
    auto db = test::open();
    composite::run(db);
    using namespace composite;
    using test::require;
    auto tx = require(db.begin_transaction());
    require(refql::create_table<membership>(db));
    auto a = require(refql::insert(db, membership{"b", 7, 1, {}}));
    std::array input{a, key{1, "x"}, a};
    auto rows = require(refql::find_many<membership>(db, input, refql::postgres::lateral_lookup{}));
    CHECK(rows.size() == 3 && rows[0] && rows[0] == rows[2] && !rows[1]);
    auto table = describe_table(db, std::type_identity<membership>{});
    CHECK(bulk_change_limits(db, table, refql::crud_operation::find).maximum == 65535 / 2);
    CHECK(bulk_change_limits(db, table, refql::crud_operation::erase).maximum == 65535 / 2);
    require(tx.rollback());
}
