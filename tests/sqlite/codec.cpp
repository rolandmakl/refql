#include "check.hpp"

#include <chrono>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using namespace refql::sqlite;
using namespace std::chrono;
using test::require;
using bytes = std::vector<std::byte>;

namespace {

enum class unmapped
{
    value,
};

struct incomplete {};

} // namespace

template<>
struct refql::sqlite::codec<incomplete>
{
    static constexpr auto storage = storage_class::integer;
};

static_assert(codable<int> && codable<std::optional<int>>);
static_assert(!codable<incomplete> && !codable<unmapped>);
static_assert(!codable<char> && !codable<long double>);
static_assert(!codable<std::string_view> && !codable<std::span<const std::byte>>);
static_assert(!codable<std::optional<std::optional<int>>>);
static_assert(!codable<std::optional<unmapped>>);
static_assert(codable<sys_time<milliseconds>> && codable<sys_time<microseconds>>);
static_assert(!codable<sys_time<nanoseconds>>);

template<class T>
concept can_bind = requires(statement& stmt, const T& value) {
    bind_value(stmt, 1, value);
};

template<class T>
concept can_read = requires(const row_view& row) {
    read_value<T>(row, 0);
};

static_assert(can_bind<std::string> && can_read<std::string>);
static_assert(!can_bind<unmapped> && !can_read<unmapped>);
static_assert(!can_bind<std::string_view> && !can_read<std::string_view>);

template<codable T>
void round_trip(connection& db, const T& value)
{
    auto stmt = require(db.prepare("SELECT ?"));
    require(bind_value(stmt, 1, value));
    auto row = test::next(stmt);
    CHECK(require(row.column_type(0)) == codec<T>::storage);
    auto decoded = require(read_value<T>(row, 0));
    require(stmt.finalize());
    CHECK(decoded == value);
}

template<codable T>
void check_null(connection& db)
{
    auto stmt = require(db.prepare("SELECT ?"));
    require(bind_value(stmt, 1, std::optional<T>{}));
    auto row = test::next(stmt);
    CHECK(require(row.is_null(0)));
    CHECK(!require(read_value<std::optional<T>>(row, 0)));
    CHECK(!read_value<T>(row, 0));
}

void nullable_columns(connection& db)
{
    auto query = require(db.prepare(
        "VALUES (NULL, NULL, NULL, NULL), (0, 0.0, '', x''), "
        "(42, 0.5, 'abc', x'00FF'), ('42', 1, x'31', 'abc')"));
    auto nulls = test::next(query);
    CHECK(!require(nulls.nullable_integer(0)) && !require(nulls.nullable_real(1)));
    CHECK(!require(nulls.nullable_text(2)) && !require(nulls.nullable_blob(3)));
    CHECK(!nulls.integer(0) && !nulls.real(1) && !nulls.text(2) && !nulls.blob(3));

    auto empty = test::next(query);
    CHECK(!nulls.nullable_integer(0));
    CHECK(require(empty.nullable_integer(0)) == 0 && require(empty.nullable_real(1)) == 0.0);
    auto text = require(empty.nullable_text(2));
    auto blob = require(empty.nullable_blob(3));
    CHECK(text && text->empty() && blob && blob->empty());

    auto values = test::next(query);
    CHECK(require(read_value<std::optional<int>>(values, 0)) == 42);
    CHECK(require(read_value<std::optional<float>>(values, 1)) == 0.5f);
    auto owned_text = require(read_value<std::optional<std::string>>(values, 2));
    auto owned_blob = require(read_value<std::optional<bytes>>(values, 3));
    auto wrong = test::next(query);
    CHECK(!wrong.nullable_integer(0) && !wrong.nullable_real(1));
    CHECK(!wrong.nullable_text(2) && !wrong.nullable_blob(3));
    CHECK(!wrong.nullable_blob(-1) && !wrong.nullable_text(4));
    require(query.finalize());
    CHECK(!wrong.nullable_real(1));
    CHECK(owned_text == "abc");
    CHECK((owned_blob == bytes{std::byte{0}, std::byte{255}}));
}

void extraction_errors(connection& db)
{
    auto query = require(db.prepare("VALUES (NULL), ('42'), (42)"));
    auto compare = [](const row_view& row, int index, int code, std::string_view operation) {
        auto primitive = row.integer(index);
        CHECK(!primitive && primitive.error().code == code);
        CHECK(primitive.error().operation == operation);
        auto same_error = [&](const auto& value) {
            CHECK(!value && value.error().code == code && value.error().extended_code == code);
            CHECK(value.error().operation == operation);
            CHECK(value.error().message == primitive.error().message);
        };
        same_error(read_value<int>(row, index));
        if (code != SQLITE_MISMATCH || !require(row.is_null(index))) {
            same_error(row.nullable_integer(index));
            same_error(read_value<std::optional<int>>(row, index));
        }
    };
    auto null = test::next(query);
    compare(null, 0, SQLITE_MISMATCH, "column");
    auto text = test::next(query);
    compare(text, 0, SQLITE_MISMATCH, "column");
    compare(null, 0, SQLITE_MISUSE, "row");
    auto number = test::next(query);
    CHECK(require(read_value<std::optional<int>>(number, 0)) == 42);
    compare(number, -1, SQLITE_RANGE, "column");
    compare(number, 1, SQLITE_RANGE, "column");
    require(query.reset());
    compare(number, -1, SQLITE_MISUSE, "row");
    auto first = test::next(query);
    require(query.finalize());
    compare(first, 0, SQLITE_MISUSE, "row");
}

int main()
{
    auto db = require(connection::open(":memory:"));
    nullable_columns(db);
    extraction_errors(db);
    round_trip(db, std::numeric_limits<std::int64_t>::min());
    round_trip(db, std::numeric_limits<std::int64_t>::max());
    round_trip(db, std::uint64_t{9223372036854775807ULL});
    round_trip(db, std::numeric_limits<unsigned>::max());
    round_trip(db, std::int8_t{-128});
    round_trip(db, std::uint8_t{255});
    round_trip(db, true);
    round_trip(db, false);
    round_trip(db, 0.1);
    round_trip(db, 0.1f);
    round_trip(db, std::numeric_limits<float>::max());
    round_trip(db, std::numeric_limits<float>::denorm_min());
    round_trip(db, std::numeric_limits<double>::lowest());
    round_trip(db, std::string{});
    round_trip(db, std::string("a\0b", 3));
    round_trip(db, bytes{});
    round_trip(db, bytes{std::byte{0}, std::byte{255}});
    round_trip(db, sys_seconds{});
    round_trip(db, sys_seconds{-86401s});
    round_trip(db, sys_seconds{4102444800s});
    round_trip(db, std::optional{0});
    round_trip(db, std::optional{false});
    round_trip(db, std::optional{std::string{}});
    round_trip(db, std::optional{bytes{}});
    round_trip(db, std::optional{sys_seconds{}});
    check_null<int>(db);
    check_null<bool>(db);
    check_null<double>(db);
    check_null<std::string>(db);
    check_null<bytes>(db);
    check_null<sys_seconds>(db);

    auto query = require(db.prepare(
        "SELECT -1, 128, 256, 2, 1.0, 0.1, 1e100, 1e-100, 1e999, '1', x'31'"));
    auto row = test::next(query);
    CHECK(!read_value<unsigned>(row, 0));
    auto overflow = read_value<std::int8_t>(row, 1);
    CHECK(!overflow && overflow.error().code == SQLITE_MISMATCH);
    CHECK(overflow.error().operation == "codec");
    CHECK(!read_value<std::uint8_t>(row, 2));
    CHECK(!read_value<bool>(row, 0));
    CHECK(!read_value<std::optional<bool>>(row, 3));
    CHECK(!read_value<int>(row, 4));
    CHECK(!read_value<sys_seconds>(row, 4));
    CHECK(!read_value<double>(row, 0));
    CHECK(!read_value<float>(row, 5));
    CHECK(!read_value<float>(row, 6));
    CHECK(!read_value<float>(row, 7));
    CHECK(!read_value<double>(row, 8));
    CHECK(!read_value<std::optional<unsigned>>(row, 0));
    CHECK(!read_value<std::optional<std::int8_t>>(row, 1));
    CHECK(!read_value<std::optional<sys_seconds>>(row, 4));
    CHECK(!read_value<std::optional<float>>(row, 5));
    CHECK(!read_value<std::optional<float>>(row, 6));
    CHECK(!read_value<std::optional<double>>(row, 8));
    CHECK(!read_value<std::optional<int>>(row, 9));
    CHECK(!read_value<bytes>(row, 9));
    CHECK(!read_value<std::string>(row, 10));
    auto bad_index = read_value<std::optional<int>>(row, 11);
    CHECK(!bad_index && bad_index.error().code == SQLITE_RANGE);
    require(query.reset());
    auto stale = read_value<std::optional<int>>(row, 0);
    CHECK(!stale && stale.error().code == SQLITE_MISUSE);

    auto stmt = require(db.prepare("SELECT ?"));
    CHECK(!bind_value(stmt, 1, std::numeric_limits<std::uint64_t>::max()));
    CHECK(!bind_value(stmt, 1, std::numeric_limits<double>::quiet_NaN()));
    CHECK(!bind_value(stmt, 1, std::numeric_limits<float>::infinity()));
    CHECK(!bind_value(stmt, 0, std::optional<int>{}));
    require(bind_value(stmt, 1, sys_seconds{-101s}));
    CHECK(require(test::next(stmt).integer(0)) == -101);
    require(stmt.reset());
    require(bind_value(stmt, 1, true));
    CHECK(require(test::next(stmt).integer(0)) == 1);
    require(stmt.reset());
    require(bind_value(stmt, 1, false));
    CHECK(require(test::next(stmt).integer(0)) == 0);

    require(db.execute("CREATE TABLE sample(body TEXT, payload BLOB)"));
    auto insert = require(db.prepare("INSERT INTO sample VALUES (?, ?)"));
    require(bind_value(insert, 1, std::string("A\0B", 3)));
    require(bind_value(insert, 2, bytes{std::byte{42}}));
    require(insert.execute());
    auto select = require(db.prepare("SELECT body, payload FROM sample"));
    auto stored = test::next(select);
    auto body = require(read_value<std::string>(stored, 0));
    auto payload = require(read_value<bytes>(stored, 1));
    CHECK(!require(select.step()));
    CHECK(body == std::string("A\0B", 3));
    CHECK(payload == bytes{std::byte{42}});
}
