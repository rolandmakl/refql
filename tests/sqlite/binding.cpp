#include "check.hpp"

#include <algorithm>
#include <array>
#include <limits>

using namespace refql::sqlite;
using test::require;
using test::next;
using namespace std::string_view_literals;

int main()
{
    auto db = require(connection::open(":memory:"));
    auto query = require(db.prepare("SELECT ?, ?, ?, ?, ?, ?, ?, ?"));
    CHECK(!query.bind(0, 1) && !query.bind(9, nullptr));
    const char* missing = nullptr;
    CHECK(!query.bind(1, missing));
    CHECK(!query.bind(1, std::numeric_limits<std::uint64_t>::max()));
    CHECK(!query.bind(1, std::numeric_limits<double>::quiet_NaN()));
    CHECK(!query.bind(1, std::numeric_limits<double>::infinity()));

    constexpr auto low = std::numeric_limits<std::int64_t>::min();
    constexpr auto high = std::numeric_limits<std::int64_t>::max();
    constexpr auto text = "O'Brien'); DROP TABLE t; --\0after"sv;
    constexpr std::array bytes{std::byte{0}, std::byte{255}, std::byte{1}};
    require(query.bind(1, low));
    require(query.bind(2, high));
    require(query.bind(3, -1.25));
    require(query.bind(4, std::string(text)));
    {
        auto buffer = bytes;
        require(query.bind(5, buffer));
        buffer.fill(std::byte{0});
    }
    require(query.bind(6, nullptr));
    require(query.bind(7, std::string_view{}));
    require(query.bind(8, std::span<const std::byte>{}));

    auto row = next(query);
    CHECK(require(row.integer(0)) == low);
    CHECK(require(row.integer(1)) == high);
    CHECK(require(row.real(2)) == -1.25);
    CHECK(require(row.text(3)) == text);
    CHECK(std::ranges::equal(require(row.blob(4)), bytes));
    CHECK(require(row.is_null(5)));
    CHECK(!row.integer(5) && !row.text(5) && !row.blob(5));
    CHECK(require(row.text(6)).empty() && !require(row.is_null(6)));
    CHECK(require(row.blob(7)).empty() && !require(row.is_null(7)));
    CHECK(!row.real(0) && !row.integer(2) && !row.text(4) && !row.blob(3));
    auto mismatch = row.integer(3);
    CHECK(!mismatch && mismatch.error().code == SQLITE_MISMATCH);
    std::string copy(require(row.text(3)));
    require(query.finalize());
    CHECK(copy == text);
}
