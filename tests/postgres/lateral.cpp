#include "check.hpp"

#include <refql/crud.hpp>

namespace {

using test::require;
using refql::batch_size;
using refql::postgres::lateral_lookup;

struct [[=refql::table{"wanted"}]] item
{
    std::optional<int> pos;
    [[=refql::primary_key{}, =refql::column{"k\"ey"}]] std::string key;
    std::string name;
    bool operator==(const item&) const = default;
};

struct probe
{
    [[=refql::primary_key{}]] int id;
    bool prepared;
    bool correlated;
};

struct checked_item
{
    [[=refql::primary_key{}]] std::uint64_t id;
    std::uint64_t number;
};

template<class Policy>
concept accepts = requires(refql::postgres::connection& db, std::vector<std::string> keys, Policy options) {
    refql::find_many<item>(db, keys, options);
    refql::prepare_find_many<item>(db, keys.size(), options);
};

template<class Policy>
concept combinable = requires(Policy p) { lateral_lookup{} | p; };

template<class Policy>
concept updates = requires(refql::postgres::connection& db, std::vector<item>& rows, Policy options) {
    refql::update_many(db, rows, options);
};

template<class Policy>
concept erases = requires(refql::postgres::connection& db, std::vector<std::string>& keys, Policy options) {
    refql::erase_many<item>(db, keys, options);
};

static_assert(!updates<lateral_lookup>);
static_assert(!erases<decltype(lateral_lookup{} | batch_size{})>);
static_assert(accepts<lateral_lookup>);
static_assert(accepts<refql::policy_set<lateral_lookup>>);
static_assert(accepts<decltype(lateral_lookup{} | batch_size{})>);
static_assert(accepts<decltype(batch_size{} | lateral_lookup{})>);
static_assert(!accepts<refql::postgres::pipelined>);
static_assert(!accepts<decltype(lateral_lookup{} | refql::without_keys)>);
static_assert(!combinable<refql::postgres::binary_copy>);
static_assert(!combinable<refql::postgres::pipelined>);
static_assert(!combinable<lateral_lookup>);

void dispatch(auto& db)
{
    // Observe the actual query and whether B11 skipped named preparation.
    require(db.execute(R"(CREATE VIEW public.probe AS SELECT 1 AS id, EXISTS (
        SELECT FROM pg_prepared_statements WHERE name LIKE 'refql_%') AS prepared,
        position('LEFT JOIN LATERAL' in current_query()) > 0 AS correlated)"));
    std::vector<int> keys(129, 1);
    auto check = [&](auto options, bool named, bool lateral) {
        auto rows = require(refql::find_many<probe>(db, keys, options));
        CHECK(rows.size() == keys.size());
        for (auto& row : rows)
            CHECK(row && row->prepared == named && row->correlated == lateral);
    };
    auto defaults = require(refql::find_many<probe>(db, keys));
    CHECK(defaults.front()->prepared && !defaults.front()->correlated);
    check(batch_size{}, false, false);
    check(lateral_lookup{}, true, true);
    check(refql::policy_set{lateral_lookup{}}, true, true);
    check(lateral_lookup{} | batch_size{}, false, true);
    check(batch_size{129} | lateral_lookup{}, false, true);
    check(lateral_lookup{} | batch_size{128}, true, true);
    keys.resize(513, 1);
    check(lateral_lookup{} | batch_size{}, true, true);
    auto prepared = require(refql::prepare_find_many<probe>(db, keys.size(), lateral_lookup{} | batch_size{}));
    auto rows = require(prepared.execute(keys));
    CHECK(rows.front()->correlated && rows.back()->correlated);
    auto plans = require(db.execute(R"(SELECT FROM pg_prepared_statements WHERE name LIKE 'refql_%'
        AND statement LIKE '%LEFT JOIN LATERAL%LIMIT 2%' AND cardinality(parameter_types) IN (1, 512))"));
    CHECK(plans.row_count() == 2);
}

void lookups(auto& db)
{
    auto options = lateral_lookup{} | batch_size{2};
    const std::string keys[]{"x' OR true --", "miss", "b", "b", "x' OR true --"};
    CHECK(require(refql::find_many<item>(db, std::span(keys).first(0), lateral_lookup{})).empty());
    CHECK(!refql::prepare_find_many<item>(db, 0, options));
    CHECK(!refql::find_many<item>(db, keys, batch_size{0} | lateral_lookup{}));
    require(refql::create_table<item>(db));
    const item data[]{{{}, keys[0], "first"}, {42, "b", "second"}};
    require(refql::insert_many(db, data));
    const std::vector<std::optional<item>> expected{data[0], {}, data[1], data[1], data[0]};
    CHECK(require(refql::find_many<item>(db, keys, lateral_lookup{})) == expected);
    CHECK(require(refql::find_many<item>(db, keys, options)) == expected);
    auto plan = require(refql::prepare_find_many<item>(db, 5, batch_size{2} | lateral_lookup{}));
    CHECK(!plan.execute(std::span(keys).first(4)));
    auto rows = require(plan.execute(keys));
    CHECK(rows == expected);
    const std::string other[]{"b", "b", "miss", keys[0], "miss"};
    const std::vector<std::optional<item>> changed{data[1], data[1], {}, data[0], {}};
    CHECK(require(plan.execute(other)) == changed);
    rows[0]->name.clear();
    CHECK(rows[4]->name == "first");
    require(db.execute("SAVEPOINT change_rows"));
    require(db.execute("DELETE FROM public.wanted"));
    CHECK(require(plan.execute(keys)) == std::vector<std::optional<item>>(5));
    require(db.execute("ROLLBACK TO change_rows"));
    CHECK(require(plan.execute(keys)) == expected);
}

void errors(auto& db)
{
    require(db.execute("CREATE TABLE public.checked_item(id bigint, number bigint)"));
    require(db.execute("INSERT INTO public.checked_item VALUES (1, 1), (2, -1)"));
    constexpr auto options = lateral_lookup{} | batch_size{1};
    auto plan = require(refql::prepare_find_many<checked_item>(db, 2, options));
    const std::uint64_t pair[]{1, 2};
    const std::uint64_t overflow[]{1, UINT64_MAX};
    CHECK(!plan.execute(overflow));
    CHECK(!refql::find_many<checked_item>(db, overflow, lateral_lookup{}));
    auto invalid = plan.execute(pair);
    CHECK(!invalid && invalid.error().message.contains("number"));
    require(db.execute("UPDATE public.checked_item SET number = 2 WHERE id = 2"));
    CHECK(require(plan.execute(pair))[1]->number == 2);
    require(db.execute("INSERT INTO public.checked_item VALUES (2, 3), (2, 4)"));
    auto multiple = refql::find_many<checked_item>(db, pair, lateral_lookup{});
    CHECK(!multiple && multiple.error().message.contains("multiple matches"));
    CHECK(!plan.execute(pair));
}

} // namespace

int main()
{
    auto db = test::open();
    auto tx = require(db.begin_transaction());
    dispatch(db);
    lookups(db);
    errors(db);
    require(tx.rollback());
    CHECK(!require(refql::validate_table<item>(db)).valid());
    const std::string keys[]{"b"};
    auto missing = refql::find_many<item>(db, keys, lateral_lookup{});
    CHECK(!missing && missing.error().sqlstate == "42P01");
}
