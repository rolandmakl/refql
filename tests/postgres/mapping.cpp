#include "check.hpp"
#include "../shared/mapping.hpp"
#include "../shared/decoder.hpp"

using namespace refql::postgres;
using test::require;

int main()
{
    auto db = test::open();
    parameter_list writer;
    contract::mapping(writer, [&](auto read) {
        auto data = require(db.execute(R"(SELECT $2 AS score, $1 AS "display name")", writer));
        read(require(data.row(0)));
    });
    CHECK(!bind_record(writer, contract::entry{}));
    for (auto sql : {"SELECT 1 AS score", "SELECT 1 AS score, 2 AS score",
                     R"(SELECT 1 AS score, 2 AS "display name")"}) {
        auto data = require(db.execute(sql));
        CHECK(!read_record<contract::entry>(require(data.row(0))));
    }
    contract::check_decoding([&](auto sql, auto run) {
        auto rows = require(db.execute(sql));
        int index = 0;
        return run([&] { return require(rows.row(index++)); });
    });
}
