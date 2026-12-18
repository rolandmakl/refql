#include "../sqlite/check.hpp"
#include "../shared/mapping.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    auto writer = test::require(db.prepare(R"(SELECT score, "display name" FROM
        (SELECT ? AS "display name", ? AS score))"));
    contract::mapping(writer, [&](auto read) { read(test::next(writer)); });
}
