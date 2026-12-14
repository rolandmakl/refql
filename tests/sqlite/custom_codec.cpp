#include "check.hpp"

namespace {

enum class priority
{
    low,
    high,
};

}

// Stable storage codes independent of the C++ enumerator values.
template<>
struct refql::sqlite::codec<priority>
{
    static constexpr auto storage = storage_class::integer;

    static result<void> bind(statement& stmt, int index, priority value)
    {
        switch (value) {
        case priority::low:  return bind_value(stmt, index, 10);
        case priority::high: return bind_value(stmt, index, 20);
        }
        return codec_error("invalid priority");
    }

    static result<priority> read(const row_view& row, int index)
    {
        return read_value<int>(row, index).and_then([](int code) -> result<priority> {
            switch (code) {
            case 10: return priority::low;
            case 20: return priority::high;
            default: return codec_error("unknown priority code");
            }
        });
    }
};

using namespace refql::sqlite;
using test::require;

static_assert(codable<priority>);
static_assert(codable<std::optional<priority>>);
static_assert(codec<std::optional<priority>>::storage == storage_class::integer);

int main()
{
    auto db = require(connection::open(":memory:"));
    auto stmt = require(db.prepare("SELECT ?, ?, ?, 30, '10', NULL"));
    CHECK(!bind_value(stmt, 1, static_cast<priority>(99)));
    require(bind_value(stmt, 1, priority::low));
    require(bind_value(stmt, 2, std::optional{priority::high}));
    require(bind_value(stmt, 3, std::optional<priority>{}));

    auto row = test::next(stmt);
    CHECK(require(row.integer(0)) == 10);
    CHECK(require(read_value<priority>(row, 0)) == priority::low);
    CHECK(require(row.integer(1)) == 20);
    CHECK(require(read_value<std::optional<priority>>(row, 1)) == priority::high);
    CHECK(!require(read_value<std::optional<priority>>(row, 2)));
    auto unknown = read_value<std::optional<priority>>(row, 3);
    CHECK(!unknown && unknown.error().message == "unknown priority code");
    CHECK(!read_value<priority>(row, 4));
    CHECK(!read_value<priority>(row, 5));
}
