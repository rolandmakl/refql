#include <refql/postgres/pmr.hpp>
#include <refql/postgres/pmr.hpp>
#include "check.hpp"
#include "../shared/pmr_codec.hpp"

using namespace refql::postgres;
using test::require;
static_assert(codable<pmr_tests::text> && bindable<std::optional<pmr_tests::bytes>>);
static_assert(!bindable<std::optional<std::optional<pmr_tests::text>>>);

int main()
{
    auto db = test::open();
    parameter_list params;
    CHECK(!bind_value(params, 1, std::pmr::string("a\0b", 3)));
    pmr_tests::bind(params);
    auto rows = require(db.execute("SELECT $1, $2, $3, $4, $5, $6", params));
    params.clear();
    pmr_tests::check(require(rows.row(0)));
}
