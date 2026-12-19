#include <chrono>
#include <limits>
#include <optional>
#include <string>
#include <vector>
#include <refql/sqlite/mapping.hpp>

#include "../sqlite/check.hpp"

using namespace refql::sqlite;
using test::require;
using test::next;

namespace {

struct person
{
    int id;
    std::string name;
    std::optional<int> age;

    bool operator==(const person&) const = default;
};

struct sample
{
    std::chrono::sys_seconds time;
    bool valid;
    std::vector<std::byte> payload;
    double reading;

    bool operator==(const sample&) const = default;
};

struct unsupported { std::string_view borrowed; };
struct with_union { int id; union { double x; float y; }; };
struct immutable { const int id = 0; };
struct no_default { explicit no_default(int); int id; };

static_assert(mappable_record<person> && mappable_record<sample>);
static_assert(!mappable_record<unsupported>);
static_assert(!mappable_record<with_union>);
static_assert(!mappable_record<immutable>);
static_assert(!mappable_record<no_default>);
static_assert(!mappable_record<int>);

void people(connection& db)
{
    require(db.execute("CREATE TABLE people(id INTEGER, name TEXT, age INTEGER)"));
    auto insert = require(db.prepare("INSERT INTO people VALUES (?, ?, ?)"));
    const person first{17, std::string("O'Brien\0Ada", 11), std::nullopt};
    const person second{18, "", 0};
    require(bind_record(insert, person(first))); // Source destroyed before execution.
    require(insert.execute());
    require(insert.reset());
    require(bind_record(insert, second));
    require(insert.execute());

    auto query = require(db.prepare("SELECT age, id, name FROM people ORDER BY id"));
    auto row = next(query);
    CHECK(require(row.is_null(0)) && require(row.integer(1)) == first.id);
    CHECK(require(row.text(2)) == first.name);
    auto decoded = require(read_record<person>(row));
    auto other = require(read_record<person>(next(query)));
    auto stale = read_record<person>(row);
    CHECK(!stale && stale.error().code == SQLITE_MISUSE);
    CHECK(!require(query.step()));
    require(query.finalize());
    CHECK(decoded == first);
    CHECK(other == second);
}

struct counting_row
{
    row_view row;
    int& names;

    auto column_count() const { return row.column_count(); }
    auto column_name(int i) const
    {
        ++names;
        return row.column_name(i);
    }

    template<class T>
    friend auto read_value(const counting_row& current, int i)
    {
        return refql::sqlite::read_value<T>(current.row, i);
    }

    template<class T>
    friend auto read_mapped_record(const counting_row& current, refql::detail::column_layout<T>& layout)
    {
        return refql::detail::decode_record<T>(current, refql::sqlite::detail::projection_error, layout);
    }
};

void cached_layout(connection& db)
{
    auto query = require(db.prepare(
        "SELECT 'Ada' AS name, 1 AS id, NULL AS age UNION ALL SELECT 'Ben', 2, 42 "
        "UNION ALL SELECT 'Cara', 3, 'invalid'"));
    int names = 0;
    auto fetch = [&] { return counting_row{next(query), names}; };
    refql::detail::record_decoder<person> decoder;
    CHECK(require(decoder.decode(fetch())).id == 1);
    auto moved = std::move(decoder);
    CHECK(require(moved.decode(fetch())).age == 42);
    auto bad = moved.decode(fetch());
    CHECK(!bad && bad.error().message.starts_with("age: "));
    CHECK(names == 3);
}

void samples(connection& db)
{
    require(db.execute("CREATE TABLE samples(at INTEGER, ok INTEGER, data BLOB, value REAL)"));
    const sample input{std::chrono::sys_seconds{std::chrono::seconds{-14}}, true,
                       {std::byte{0}, std::byte{255}}, 12.5};
    auto insert = require(db.prepare("INSERT INTO samples VALUES (?, ?, ?, ?)"));
    require(bind_record(insert, input));
    require(insert.execute());

    auto query = require(db.prepare(
        "SELECT data AS payload, value AS reading, ok AS valid, at AS time FROM samples"));
    auto output = require(read_record<sample>(next(query)));
    require(query.finalize());
    CHECK(output == input);
}

void invalid_projections(connection& db)
{
    for (auto sql : {
        "SELECT 1 AS id, 'Ada' AS name",
        "SELECT 1 AS id, 'Ada' AS name, NULL AS age, 3 AS extra",
        "SELECT 1 AS id, 'Ada' AS name, 2 AS id",
        "SELECT 1 AS ID, 'Ada' AS name, 2 AS age",
        "SELECT 1 AS id, 'Ada' AS name, 2 AS unknown"
    }) {
        auto stmt = require(db.prepare(sql));
        auto invalid = read_record<person>(next(stmt));
        CHECK(!invalid && invalid.error().operation == "read_record");
    }

    auto query = require(db.prepare(
        "SELECT NULL AS id, 'Ada' AS name, 42 AS age "
        "UNION ALL SELECT 1, 'Ada', '42' "
        "UNION ALL SELECT 1, 'Ada', 9223372036854775807"));
    auto null_id = read_record<person>(next(query));
    CHECK(!null_id && null_id.error().code == SQLITE_MISMATCH);
    CHECK(null_id.error().message.starts_with("id: "));
    auto wrong_type = read_record<person>(next(query));
    CHECK(!wrong_type && wrong_type.error().message.starts_with("age: "));
    auto overflow = read_record<person>(next(query));
    CHECK(!overflow && overflow.error().operation == "codec");
    CHECK(overflow.error().message.starts_with("age: "));
}

void invalid_bindings(connection& db)
{
    for (auto sql : {"SELECT ?, ?", "SELECT ?, ?, ?, ?", "SELECT ?3",
                     "SELECT :id, :name, :age", "SELECT ?1, ?2, ?3"}) {
        auto stmt = require(db.prepare(sql));
        auto invalid = bind_record(stmt, person{});
        CHECK(!invalid && invalid.error().operation == "bind_record");
    }

    auto short_stmt = require(db.prepare("SELECT ?, ?"));
    require(short_stmt.bind(1, 21));
    CHECK(!bind_record(short_stmt, person{}));
    CHECK(require(next(short_stmt).integer(0)) == 21); // Shape errors precede all binds.

    auto query = require(db.prepare("SELECT ?, ?, ?, ?"));
    require(bind_record(query, sample{}));
    sample bad{};
    bad.valid = true;
    bad.reading = std::numeric_limits<double>::infinity();
    auto invalid = bind_record(query, bad);
    CHECK(!invalid && invalid.error().message.starts_with("reading: "));
    auto row = next(query);
    for (int i = 0; i < 4; ++i)
        CHECK(require(row.is_null(i)));
    CHECK(!bind_record(query, sample{})); // Must reset first.
    require(query.finalize());
    CHECK(!bind_record(query, sample{}));
}

} // namespace

int main()
{
    auto db = require(connection::open(":memory:"));
    people(db);
    cached_layout(db);
    samples(db);
    invalid_projections(db);
    invalid_bindings(db);
}
