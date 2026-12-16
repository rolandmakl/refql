#include <refql/query.hpp>
#include <refql/tag.hpp>

#include "../schema/relations.hpp"
#include "../sqlite/check.hpp"

using refql::field;
using refql::sqlite::connection;
using refql::sqlite::read_value;
using test::require;

namespace {

using seconds = std::chrono::sys_seconds;
using total = std::optional<std::int64_t>;
using mean = std::optional<double>;

struct [[=refql::table{"group"}]] reading
{
    int id;
    [[=refql::column{"raw\"value"}]] std::optional<int> value;
    float weight;
    std::string name;
    seconds measured;
    bool active;
};

constexpr auto id = field<^^reading::id>;
constexpr auto value = field<^^reading::value>;
constexpr auto weight = field<^^reading::weight>;
constexpr auto name = field<^^reading::name>;
constexpr auto measured = field<^^reading::measured>;
constexpr auto active = field<^^reading::active>;

template<class Query>
auto one(connection& db, const Query& query)
{
    auto rows = require(refql::execute(db, query));
    CHECK(rows.size() == 1);
    auto cursor = require(refql::stream(db, query));
    auto row = require(cursor.next());
    CHECK(row.has_value() && *row == rows.front());
    CHECK(!require(cursor.next()));
    return rows.front();
}

auto summary(auto query)
{
    return query.project(refql::count(), refql::count(value), refql::min(value),
                         refql::max(value), refql::sum(value), refql::avg(value));
}

using stats = std::tuple<std::int64_t, std::int64_t, std::optional<int>, std::optional<int>, total, mean>;
static_assert(std::same_as<decltype(summary(refql::select<reading>()))::row_type, stats>);
static_assert(std::same_as<decltype(refql::count())::value_type, std::int64_t>);
static_assert(std::same_as<decltype(refql::min(weight))::value_type, std::optional<float>>);
static_assert(std::same_as<decltype(refql::sum(weight))::value_type, mean>);
static_assert(std::same_as<decltype(refql::min(measured))::value_type, std::optional<seconds>>);

struct report
{
    std::int64_t rows;
    total sum;
    mean average;
    [[=refql::transient{}]] int scratch = 7;

    bool operator==(const report&) const = default;
};

void results(connection& db)
{
    auto base = refql::select<reading>();
    CHECK(one(db, summary(base)) == stats(0, 0, {}, {}, {}, {}));
    CHECK(!one(db, base.project(refql::min(id))));
    CHECK(!one(db, base.project(refql::sum(weight))));
    CHECK(one(db, base.project(refql::count())) == 0);
    require(db.execute(R"(INSERT INTO "group" VALUES
        (1,NULL,0.5,'Zed',42,1),(2,3,1.5,'Ada',5,0),(3,6,2.5,'Bo',12,1),(4,9,3.5,'Cy',11,0))"));
    CHECK(one(db, summary(base.where(value.is_null()))) == stats(1, 0, {}, {}, {}, {}));
    CHECK(one(db, summary(base.where(id > 4))) == stats(0, 0, {}, {}, {}, {}));
    CHECK(one(db, summary(base)) == stats(4, 3, 3, 9, 18, 6.0));
    CHECK(one(db, base.project(refql::count(active))) == 4);
    CHECK(one(db, base.project(refql::max(weight))) == 3.5f);
    CHECK(one(db, base.project(refql::min(name), refql::max(name))) ==
          std::make_tuple(std::optional<std::string>{"Ada"}, std::optional<std::string>{"Zed"}));
    CHECK(one(db, base.project(refql::min(measured))) == seconds{std::chrono::seconds{5}});
    CHECK(one(db, base.project(refql::sum(weight), refql::avg(weight))) == std::make_tuple(mean{8}, mean{2}));

    auto filtered = base.where(id >= 1).dynamic();
    auto runtime = require(filtered.resolve("id"));
    filtered.where(require(runtime.in({1, 2, 3}))).limit(1).offset(0);
    auto selected = summary(filtered);
    static_assert(std::same_as<decltype(selected)::row_type, stats>);
    auto rows = one(db, selected);
    auto statement = require(db.prepare(R"(SELECT COUNT(*), COUNT("raw""value"), MIN("raw""value"),
        MAX("raw""value"), SUM("raw""value"), AVG("raw""value") FROM "group"
        WHERE id >= ? AND id IN (?, ?, ?) LIMIT ? OFFSET ?)"));
    for (int i = 0; auto n : {1, 1, 2, 3, 1, 0})
        require(statement.bind(++i, n));
    auto row = test::next(statement);
    stats expected{require(read_value<std::int64_t>(row, 0)), require(read_value<std::int64_t>(row, 1)),
                   require(read_value<std::optional<int>>(row, 2)), require(read_value<std::optional<int>>(row, 3)),
                   require(read_value<total>(row, 4)), require(read_value<mean>(row, 5))};
    CHECK(rows == expected && rows == stats(3, 2, 3, 6, 9, 4.5));
    auto named = filtered.project<report>(
        refql::into<^^report::average>(refql::avg(value)),
        refql::into<^^report::rows>(refql::count()),
        refql::into<^^report::sum>(refql::sum(value)));
    CHECK(one(db, named) == report(3, 9, 4.5));
    CHECK(require(refql::execute(db, summary(base.limit(0)))).empty());
    CHECK(require(refql::execute(db, summary(base.offset(1)))).empty());
    auto sorted = summary(base.dynamic().order_by(id.ascending()));
    CHECK(!refql::execute(db, sorted) && !refql::stream(db, sorted));
}

void joins(connection& db)
{
    using fixtures::membership;
    using fixtures::group;
    require(refql::create_table<group>(db));
    require(refql::create_table<membership>(db));
    require(db.execute(R"(INSERT INTO "group""s" VALUES (1,'alpha',1),(2,'beta',2))"));
    require(db.execute("INSERT INTO membership VALUES (1,1,'beta'),(2,1,NULL)"));
    constexpr auto parent = refql::source<group, refql::tag<>>;
    constexpr auto child = refql::source<membership, refql::tag<>>;
    auto base = refql::select(parent).left_join(child, child.column<^^membership::owner>());
    auto key = child.column<^^membership::id>();
    auto joined = base.dynamic().project(refql::count(), refql::count(key), refql::sum(key),
                                         refql::count(child.column<^^membership::sponsor>()));
    constexpr auto terms = decltype(joined.projection)::terms;
    static_assert(terms[0].aggregate == refql::aggregate_kind::count_rows);
    static_assert(terms[1].aggregate == refql::aggregate_kind::count);
    static_assert(terms[2].column == refql::column_ref{1, 0});
    static_assert(terms[2].input == refql::aggregate_input::i32);
    CHECK(one(db, joined) == std::make_tuple(3, 2, total{3}, 1));
    auto missing = base.where(parent.column<^^group::id>() == 2)
        .project(refql::count(), refql::count(key), refql::avg(key));
    CHECK(one(db, missing) == std::make_tuple(1, 0, mean{}));
}

struct amounts
{
    std::int64_t large;
    std::uint8_t small;
    double rate;
};

void errors(connection& db)
{
    auto base = refql::select<amounts>();
    auto large = field<^^amounts::large>;
    auto small = field<^^amounts::small>;
    auto rate = field<^^amounts::rate>;
    require(refql::create_table<amounts>(db));
    require(db.execute("INSERT INTO amounts VALUES (9223372036854775807,255,1e308),(1,255,1e308)"));
    CHECK(one(db, base.project(refql::sum(small))) == 510);
    auto fails = [&](auto expression, int code) {
        auto q = base.project(expression);
        auto rows = refql::execute(db, q);
        CHECK(!rows && rows.error().code == code);
        auto cursor = require(refql::stream(db, q));
        auto row = cursor.next();
        CHECK(!row && row.error().code == code);
    };
    fails(refql::sum(large), SQLITE_ERROR);
    fails(refql::sum(rate), SQLITE_MISMATCH);
    require(db.execute("UPDATE amounts SET small = -1, large = 'invalid' WHERE large = 1"));
    fails(refql::avg(large), SQLITE_MISMATCH);
    fails(refql::sum(large), SQLITE_MISMATCH);
    fails(refql::max(small), SQLITE_MISMATCH);
    require(db.execute("UPDATE amounts SET small = 256"));
    fails(refql::sum(small), SQLITE_MISMATCH);
    CHECK(sqlite3_next_stmt(db.handle(), nullptr) == nullptr);
    require(db.execute("UPDATE amounts SET small = 0"));
    CHECK(one(db, base.project(refql::sum(small))) == 0);
}

void invalid_descriptions(connection& db)
{
    using enum refql::aggregate_kind;
    using refql::aggregate_input::i32, refql::aggregate_input::text;
    auto description = refql::select<reading>().description;
    auto rejected = [&](std::initializer_list<refql::projection_term> terms) {
        auto request = description;
        request.projection = terms;
        auto write = [](refql::sqlite::statement&) -> refql::result<void> { return {}; };
        auto result = refql::sqlite::open_select(db, {request, write});
        return !result && result.error().code == SQLITE_MISUSE;
    };
    CHECK(rejected({{{0, 1}, count_rows}}));
    CHECK(rejected({{{0, 99}, minimum, i32}}));
    CHECK(rejected({{{0, 1}, sum, text}}));
    CHECK(rejected({{{0, 1}, average}}));
    CHECK(rejected({{{0, 1}, static_cast<refql::aggregate_kind>(99)}}));
    CHECK(rejected({{{}, count_rows}, {{0, 0}}}));
}

} // namespace

int main()
{
    auto db = require(connection::open(":memory:"));
    require(refql::create_table<reading>(db));
    results(db);
    joins(db);
    errors(db);
    invalid_descriptions(db);
}
