#include <refql/query.hpp>

#include "../sqlite/check.hpp"

using refql::field;
using refql::sqlite::connection;
using refql::sqlite::read_value;
using test::require;

namespace {

using key = std::optional<std::string>;
using total = std::optional<std::int64_t>;

struct reading
{
    int id;
    [[=refql::column{"g\"roup"}]] key region;
    int batch;
    std::optional<int> points;
};

constexpr auto id = field<^^reading::id>;
constexpr auto region = field<^^reading::region>;
constexpr auto batch = field<^^reading::batch>;
constexpr auto points = field<^^reading::points>;

struct report
{
    key region;
    std::int64_t rows;
    total sum;
    bool operator==(const report&) const = default;
};

template<class Query>
auto both(connection& db, const Query& query)
{
    auto rows = require(refql::execute(db, query));
    auto cursor = require(refql::stream(db, query));
    for (const auto& expected : rows) {
        auto row = require(cursor.next());
        CHECK(row && *row == expected);
    }
    CHECK(!require(cursor.next()));
    return rows;
}

void groups(connection& db)
{
    auto base = refql::select<reading>();
    auto groups = base.group_by(region).order_by(refql::count().descending(), region.ascending());
    auto mapped = groups.project<report>(
        refql::into<^^report::sum>(refql::sum(points)),
        refql::into<^^report::region>(region),
        refql::into<^^report::rows>(refql::count()));
    CHECK(both(db, mapped).empty());
    require(db.execute(R"(INSERT INTO reading VALUES
        (1,NULL,1,NULL),(2,NULL,1,NULL),(3,'a',1,5),(4,'a',1,7),
        (5,'a',2,14),(6,'b',1,NULL),(7,'b',1,4),(8,'c',2,12))"));
    CHECK((both(db, mapped) == std::vector<report>{{"a",3,26},{{},2,{}},{"b",2,4},{"c",1,12}}));
    CHECK((both(db, groups.project(region)) == std::vector<key>{"a", {}, "b", "c"}));
    CHECK((both(db, groups.project(refql::count(points))) == std::vector<std::int64_t>{3,0,1,1}));
    auto absent = groups.having(refql::sum(points) == std::nullopt && region.is_null());
    CHECK((both(db, absent.project(refql::count())) == std::vector<std::int64_t>{2}));
    auto present = base.order_by(region.descending()).group_by(region)
        .having(refql::sum(points) != std::nullopt).offset(1).project(region);
    CHECK((both(db, present) == std::vector<key>{"b", "a"}));
    auto query = base.where(id > 0).group_by(region, batch)
        .having(refql::count() >= 2 && (refql::avg(points) >= 4.0 || refql::sum(points).is_null()))
        .having(!(batch > 1)).order_by(refql::sum(points).descending(), region.ascending())
        .project(region, batch, refql::count(points), refql::sum(points));
    using row = std::tuple<key, int, std::int64_t, total>;
    static_assert(std::same_as<decltype(query)::row_type, row>);
    auto rows = both(db, query);
    auto sql = require(db.prepare(R"(SELECT "g""roup", batch, COUNT(points), SUM(points)
        FROM reading WHERE id > 0 GROUP BY "g""roup", batch
        HAVING COUNT(*) >= 2 AND (AVG(points) >= 4.0 OR SUM(points) IS NULL) AND NOT (batch > 1)
        ORDER BY SUM(points) DESC, "g""roup" ASC)"));
    CHECK(rows.size() == 3);
    for (const auto& actual : rows) {
        auto r = test::next(sql);
        row expected{require(read_value<key>(r, 0)), require(read_value<int>(r, 1)),
                     require(read_value<std::int64_t>(r, 2)), require(read_value<total>(r, 3))};
        CHECK(actual == expected);
    }
    CHECK(!require(sql.step()));
}

void dynamic_input(connection& db)
{
    auto make = [] {
        auto base = refql::dynamic_select<reading>();
        auto column = require(base.resolve("id"));
        base.where(require(column.in({3,4,5,6,7,8}))).where(id > 2);
        std::string cutoff = "a";
        auto grouped = base.group_by(region).having(refql::max(region) >= std::string_view(cutoff))
            .having(refql::count() >= 1).order_by(refql::sum(points).descending())
            .limit(1).offset(1).project(region);
        cutoff = "zzz";
        base.where(id < 0);
        return grouped;
    };
    auto query = make();
    auto shape = query.base.description();
    CHECK(shape.having.size() == 3 && shape.having[0].operand_index == 8
          && shape.having[1].operand_index == 9);
    CHECK((both(db, query) == std::vector<key>{"c"}));
    auto cursor = require(refql::stream(db, make()));
    CHECK(require(cursor.next()).value() == "c");
    auto empty = refql::select<reading>().where(id.in({})).group_by(region)
        .having(refql::count() > 0).project(region);
    CHECK(both(db, empty).empty());
    auto sorted = refql::dynamic_select<reading>();
    sorted.order_by(require(sorted.resolve("id")).ascending());
    auto invalid = sorted.group_by(region).project(region);
    CHECK(!refql::execute(db, invalid) && !refql::stream(db, invalid));
}

template<class Query>
concept implicitly_readable = requires(connection& db, const Query& query) { refql::execute(db, query); };
template<class Query>
concept implicitly_streamable = requires(connection& db, const Query& query) { refql::stream(db, query); };
using grouped = decltype(refql::select<reading>().group_by(region));
static_assert(!implicitly_readable<grouped> && !implicitly_streamable<grouped>);

void errors(connection& db)
{
    auto base = refql::select<reading>().where(id > 0).group_by(region);
    auto paged = base.having(refql::count() > 0).limit(2).offset(1).project(region);
    auto previous = sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, 3);
    auto result = refql::execute(db, paged);
    CHECK(!result && result.error().code == SQLITE_TOOBIG);
    sqlite3_limit(db.handle(), SQLITE_LIMIT_VARIABLE_NUMBER, previous);
    CHECK(!refql::execute(db, base.limit(-1).project(region)));

    require(db.execute("UPDATE reading SET points = 'invalid' WHERE id = 4"));
    auto fails = [&](const auto& query) {
        auto rows = refql::execute(db, query);
        CHECK(!rows && rows.error().code == SQLITE_MISMATCH);
        auto cursor = require(refql::stream(db, query));
        auto row = cursor.next();
        while (row && *row)
            row = cursor.next();
        CHECK(!row && row.error().code == SQLITE_MISMATCH);
    };
    fails(base.having(refql::avg(points) < 6.0).project(region));
    fails(base.order_by(refql::sum(points).ascending()).project(region));
    CHECK(sqlite3_next_stmt(db.handle(), nullptr) == nullptr);
}

void invalid_descriptions(connection& db)
{
    using enum refql::aggregate_kind;
    using enum refql::expression_op;
    auto rejected = [&](refql::select_description request) {
        auto write = [](refql::sqlite::statement&) -> refql::result<void> { return {}; };
        auto result = refql::sqlite::open_select(db, {request, write});
        return !result && result.error().code == SQLITE_MISUSE;
    };
    auto query = refql::select<reading>().group_by(region).having(refql::count() > 1).project(region);
    auto shape = query.base.description();
    CHECK(rejected(shape)); // No projection.
    shape.projection = query.projection.fields();
    auto invalid = shape;
    invalid.grouping = {};
    CHECK(rejected(invalid));
    const refql::column_ref duplicate[]{{0,1},{0,1}};
    invalid.grouping = duplicate;
    CHECK(rejected(invalid));
    const refql::column_ref outside[]{{1,0}};
    invalid.grouping = outside;
    CHECK(rejected(invalid));
    invalid = shape;
    invalid.predicate = shape.having; // Aggregate in WHERE.
    invalid.having = {};
    CHECK(rejected(invalid));
    invalid = shape;
    const refql::projection_term bare[]{{{0,2}}};
    invalid.projection = bare;
    CHECK(rejected(invalid));
    invalid = shape;
    const refql::sort_term order[]{{{0,2}, refql::sort_direction::descending}};
    invalid.ordering = order;
    CHECK(rejected(invalid));
    for (auto node : std::initializer_list<refql::expression_node>{
            {equal, {0,2}, 1, 1}, {greater, {}, 2, 1, count_rows}, {logical_and},
            {is_null, {0,3}, 0, 0, sum, refql::aggregate_input::text}}) {
        invalid = shape;
        invalid.having = {&node, 1};
        CHECK(rejected(invalid));
    }
}

} // namespace

int main()
{
    auto db = require(connection::open(":memory:"));
    require(refql::create_table<reading>(db));
    groups(db);
    dynamic_input(db);
    invalid_descriptions(db);
    errors(db);
}
