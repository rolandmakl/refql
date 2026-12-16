#include <refql/query.hpp>
#include <refql/tag.hpp>

#include "../sqlite/check.hpp"

using refql::field;
using refql::group_keys;
using refql::sqlite::connection;
using refql::sqlite::read_value;
using test::require;

namespace {

using number = std::optional<int>;
using total = std::optional<std::int64_t>;

struct employee
{
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"full\"name"}]] std::string name;
    [[=refql::foreign_key{^^employee::id}]] number manager_id;
    [[=refql::transient{}]] std::string scratch;
};

constexpr auto id = field<^^employee::id>;
constexpr auto name = field<^^employee::name>;
constexpr auto manager_id = field<^^employee::manager_id>;
constexpr auto parent = refql::source<employee, refql::tag<>>;
constexpr auto child = refql::source<employee, refql::tag<>>;
constexpr auto parent_id = parent.column<^^employee::id>();
constexpr auto parent_name = parent.column<^^employee::name>();
constexpr auto child_id = child.column<^^employee::id>();
constexpr auto child_name = child.column<^^employee::name>();
constexpr auto joined = refql::select(parent).left_join(child, child.column<^^employee::manager_id>());

auto summary(std::string_view column)
{
    auto input = refql::select<employee>();
    auto key = require(input.resolve(column));
    return require(input.group_by(key)).order_by(key.ascending())
        .project(group_keys, refql::count(), refql::sum(id));
}

void different_keys(connection& db)
{
    using row = std::tuple<refql::dynamic_row<employee>, std::int64_t, total>;
    static_assert(std::same_as<decltype(summary("id"))::row_type, row>);
    auto compare = [&](std::string_view column, auto field, std::string_view sql) {
        auto typed = refql::select<employee>().group_by(field).order_by(field.ascending())
            .project(field, refql::count(), refql::sum(id));
        auto expected = require(refql::execute(db, typed));
        auto rows = require(refql::execute(db, summary(column)));
        auto cursor = require(refql::stream(db, summary(column)));
        auto stmt = require(db.prepare(sql));
        auto selector = require(refql::dynamic_field<employee>::resolve(column));
        CHECK(rows.size() == expected.size());
        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto raw = test::next(stmt);
            using key_type = typename decltype(field)::member_type;
            auto reference = std::make_tuple(require(read_value<key_type>(raw, 0)),
                require(read_value<std::int64_t>(raw, 1)), require(read_value<total>(raw, 2)));
            CHECK(expected[i] == reference);
            auto check = [&](const row& result) {
                const auto& [keys, count, sum] = result;
                CHECK(keys.size() == 1 && keys.values()[0].index() == selector.index());
                CHECK(require(keys.get(selector)) == keys.values()[0]);
                CHECK(std::make_tuple(require(keys.get(field)), count, sum) == reference);
            };
            check(rows[i]);
            check(require(cursor.next()).value());
        }
        CHECK(!require(cursor.next()) && !require(stmt.step()));
    };
    compare("id", id, "SELECT id, COUNT(*), SUM(id) FROM employee GROUP BY id ORDER BY id");
    compare("full\"name", name, R"(SELECT "full""name", COUNT(*), SUM(id) FROM employee
        GROUP BY "full""name" ORDER BY "full""name")");
    compare("manager_id", manager_id, "SELECT manager_id, COUNT(*), SUM(id) FROM employee "
        "GROUP BY manager_id ORDER BY manager_id");
    auto first = require(refql::execute(db, summary("manager_id"))).front();
    CHECK(!require(std::get<0>(first).get(manager_id)) && std::get<1>(first) == 2);
    CHECK(!std::get<0>(first).get(name));
}

void joined_counts(connection& db)
{
    auto key = require(joined.resolve(parent, "id"));
    auto label = require(joined.resolve(0, "full\"name"));
    auto input = joined.dynamic();
    auto make = [&] {
        std::vector keys{label, key};
        auto groups = require(input.group_by(keys));
        keys.clear();
        return groups.order_by(refql::count(child_id).descending(), key.ascending())
            .project(group_keys, refql::count(), refql::count(child_id), refql::sum(child_id));
    };
    auto query = make();
    auto cursor = require(refql::stream(db, make()));
    input.where(parent_id < 0);
    auto rows = require(refql::execute(db, query));
    auto typed = joined.group_by(parent_name, parent_id)
        .order_by(refql::count(child_id).descending(), parent_id.ascending())
        .project(parent_name, parent_id, refql::count(), refql::count(child_id), refql::sum(child_id));
    auto expected = require(refql::execute(db, typed));
    auto stmt = require(db.prepare(R"(SELECT p."full""name", p.id, COUNT(*), COUNT(c.id), SUM(c.id)
        FROM employee p LEFT JOIN employee c ON p.id = c.manager_id
        GROUP BY p."full""name", p.id ORDER BY COUNT(c.id) DESC, p.id)"));
    CHECK(rows.size() == 5 && expected.size() == rows.size());
    for (std::size_t i = 0; i < rows.size(); ++i) {
        auto raw = test::next(stmt);
        auto reference = std::make_tuple(require(read_value<std::string>(raw, 0)),
            require(read_value<int>(raw, 1)), require(read_value<std::int64_t>(raw, 2)),
            require(read_value<std::int64_t>(raw, 3)), require(read_value<total>(raw, 4)));
        CHECK(expected[i] == reference);
        auto check = [&](const auto& result) {
            const auto& [keys, all, matches, sum] = result;
            CHECK(keys.size() == 2 && keys.values()[0].index() == 1 && keys.values()[1].index() == 0);
            CHECK(!keys.get(child_id));
            CHECK(std::make_tuple(require(keys.get(parent_name)), require(keys.get(parent_id)),
                                  all, matches, sum) == reference);
        };
        check(rows[i]);
        check(require(cursor.next()).value());
    }
    CHECK(!require(stmt.step()) && !require(cursor.next()));
    CHECK(std::get<1>(rows.back()) == 1 && std::get<2>(rows.back()) == 0 && !std::get<3>(rows.back()));

    auto child_key = require(joined.resolve(child, "id"));
    auto groups = require(joined.group_by({key, child_key}));
    auto keys_only = groups.having(require(child_key.is_null())).order_by(key.ascending()).project(group_keys);
    auto missing = require(refql::execute(db, keys_only));
    static_assert(std::same_as<decltype(missing[0].get(child_id)), refql::result<number>>);
    CHECK(missing.size() == 3 && require(missing[0].get(parent_id)) == 3);
    CHECK(!require(missing[0].get(child_id)));
    CHECK(missing[0].values()[0].index() == 0 && missing[0].values()[1].index() == 3);
}

void filters(connection& db)
{
    auto input = refql::dynamic_select<employee>();
    auto label = require(input.resolve("full\"name"));
    input.where(id.in({1, 2, 3, 4, 5})).order_by(label.ascending());
    auto groups = require(input.group_by(label));
    std::string cutoff = "Ada";
    auto query = groups.having(require(label.greater_equal(std::string_view(cutoff))))
        .having(require(label.in({"Ada", "Cy", "Di"}))).having(refql::count() > 0)
        .limit(1).offset(1).project(group_keys, refql::count());
    cutoff = "zzz";
    auto shape = query.base.description();
    CHECK(shape.having.size() == 5 && shape.having[0].operand_index == 6
        && shape.having[1].operand_index == 7 && shape.having[3].operand_index == 10);
    auto rows = require(refql::execute(db, query));
    CHECK(rows.size() == 1 && require(std::get<0>(rows.front()).get(name)) == "Cy");
    CHECK(std::get<1>(rows.front()) == 2);
    auto empty = groups.having(require(label.in({}))).having(refql::count() > 0).project(group_keys);
    CHECK(require(refql::execute(db, empty)).empty());
    auto injection = groups.having(require(label.equal("Ada' OR 1=1 --"))).project(refql::count());
    CHECK(require(refql::execute(db, injection)).empty());

    auto with_key_filter = groups.having(refql::count() >= 1)
        .having(require(label.equal("Di")) || require(label.equal("Ada"))).project(name);
    CHECK((require(refql::execute(db, with_key_filter)) == std::vector<std::string>{"Ada", "Di"}));

    auto typed = groups.having(name != "Ada" && refql::count() > 1).project(name, refql::count());
    auto result = require(refql::execute(db, typed));
    CHECK(result.size() == 1 && result.front() == std::make_tuple("Cy", 2));
    auto key = require(joined.resolve(child, "full\"name"));
    auto nulls = require(joined.group_by(key)).having(require(key.is_null()))
        .project(group_keys, refql::count(), refql::count(child_name));
    auto missing = require(refql::execute(db, nulls));
    CHECK(missing.size() == 1 && !require(std::get<0>(missing.front()).get(child_name)));
    CHECK(std::get<1>(missing.front()) == 3 && std::get<2>(missing.front()) == 0);
}

void invalid_keys(connection& db)
{
    CHECK(!joined.resolve("id") && !joined.resolve(parent, "name"));
    CHECK(!joined.resolve(child, "scratch") && !joined.resolve(2, "id"));
    CHECK(!joined.resolve(0, "id DESC; DROP TABLE employee"));
    auto key = require(joined.resolve(parent, "id"));
    auto other = require(joined.resolve(child, "id"));
    CHECK(!joined.group_by({}));
    CHECK(!joined.group_by(key, require(joined.resolve(0, "id"))));
    CHECK(!joined.group_by(std::vector{key, other, key}));
    CHECK(!other.equal("invalid"));

    auto rejected = [&](const auto& query) {
        auto result = refql::execute(db, query);
        CHECK(!result && result.error().code == -1 && result.error().message.contains("grouping key"));
        auto cursor = refql::stream(db, query);
        CHECK(!cursor && cursor.error().code == -1);
    };
    auto groups = require(joined.group_by(key));
    rejected(groups.project(child_id, refql::count()));
    rejected(groups.having(!(child_id == 3 || refql::count() == 1)).project(group_keys));
    rejected(groups.having(require(key.equal(1)) || require(other.is_null())).project(refql::count()));
    rejected(groups.order_by(child_id.ascending()).project(group_keys));
    rejected(groups.order_by(other.ascending()).project(group_keys));
    rejected(require(joined.order_by(child_id.ascending()).group_by(key)).project(refql::count()));
    auto moved = std::move(groups);
    CHECK(!refql::execute(db, groups.project(refql::count())));
    CHECK(require(refql::execute(db, moved.project(refql::count()))).size() == 5);
}

void decode_errors(connection& db)
{
    require(db.execute(R"(UPDATE employee SET "full""name" = x'00' WHERE id = 1)"));
    auto input = refql::select<employee>().where(id == 1);
    auto key = require(input.resolve("full\"name"));
    auto query = require(input.group_by(key)).project(group_keys, refql::count());
    auto rows = refql::execute(db, query);
    CHECK(!rows && rows.error().message.contains("full\"name"));
    auto cursor = require(refql::stream(db, query));
    auto row = cursor.next();
    CHECK(!row && row.error().message.contains("full\"name"));
    CHECK(sqlite3_next_stmt(db.handle(), nullptr) == nullptr);
}

} // namespace

int main()
{
    auto db = require(connection::open(":memory:"));
    require(refql::create_table<employee>(db));
    CHECK(require(refql::execute(db, summary("manager_id"))).empty());
    require(db.execute("INSERT INTO employee VALUES "
        "(1,'Ada',NULL),(2,'Bo',1),(3,'Cy',1),(4,'Di',2),(5,'Cy',NULL)"));
    different_keys(db);
    joined_counts(db);
    filters(db);
    invalid_keys(db);
    decode_errors(db);
}
