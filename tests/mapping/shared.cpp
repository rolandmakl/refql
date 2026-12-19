#include "../sqlite/check.hpp"
#include "../shared/mapping.hpp"
#include "../shared/decoder.hpp"

int main()
{
    auto db = test::require(refql::sqlite::connection::open(":memory:"));
    auto writer = test::require(db.prepare(R"(SELECT score, "display name" FROM
        (SELECT ? AS "display name", ? AS score))"));
    contract::mapping(writer, [&](auto read) { read(test::next(writer)); });
    using test::require;
    contract::check_decoding([&](auto sql, auto run) {
        auto stmt = require(db.prepare(sql));
        return run([&] { return test::next(stmt); });
    });

    // SQLite can recompile SELECT * against a reordered view after reset.
    require(db.execute("CREATE VIEW layout AS SELECT 1 AS first, 2 AS second"));
    auto stmt = require(db.prepare("SELECT * FROM layout"));
    refql::record_decoder<contract::numbers> decoder;
    auto old = test::next(stmt);
    CHECK(require(decoder.decode(old)).first == 1);
    require(stmt.reset());
    require(db.execute("DROP VIEW layout"));
    require(db.execute("CREATE VIEW layout AS SELECT 3 AS second, 4 AS first"));
    CHECK(require(decoder.decode(test::next(stmt))).first == 4);
    CHECK(!decoder.decode(old));
}
