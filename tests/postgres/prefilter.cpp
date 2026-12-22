#include "check.hpp"

#include <refql/crud.hpp>

namespace {

using test::require;
using refql::batch_size;
using refql::postgres::key_prefilter;
using db_type = refql::postgres::connection;

struct edit
{
    std::optional<int> value;
    [[=refql::primary_key{.generated = true}, =refql::column{"k\"ey"}]] std::int64_t id;
    [[=refql::unique{}]] std::string label;
};

template<class K>
struct [[=refql::table{"prefilter_keyed"}]] keyed
{
    [[=refql::primary_key{}]] K key;
    int value;
};

template<class T, class Policy>
concept updates = requires(db_type& db, std::vector<T>& rows, Policy options) {
    refql::update_many(db, rows, options);
};

template<class T, class Policy>
concept prepares = requires(db_type& db, Policy options) {
    refql::prepare_update_many<T>(db, 2, options);
};

template<class P>
concept combines = requires(P p) { key_prefilter{} | p; };

template<class P>
concept erases = requires(db_type& db, std::vector<int>& keys, P p) {
    refql::erase_many<keyed<int>>(db, keys, p);
};

static_assert(updates<edit, key_prefilter>);
static_assert(prepares<keyed<short>, refql::policy_set<key_prefilter>>);
static_assert(updates<keyed<unsigned>, decltype(batch_size{} | key_prefilter{})>);
static_assert(!updates<keyed<std::string>, key_prefilter>);
static_assert(!prepares<keyed<std::string>, decltype(key_prefilter{} | batch_size{})>);
static_assert(!updates<keyed<bool>, key_prefilter>);
static_assert(!updates<edit, decltype(key_prefilter{} | refql::without_keys)>);
static_assert(!combines<refql::postgres::lateral_lookup>);
static_assert(!combines<key_prefilter>);
static_assert(!erases<key_prefilter>);

void dispatch(db_type& db)
{
    // Observe the actual statement before a one-shot plan is destroyed.
    require(db.execute("CREATE TEMP TABLE observed(named boolean, filtered boolean)"));
    require(db.execute(R"(CREATE FUNCTION public.observe_edit() RETURNS trigger LANGUAGE plpgsql AS $$
        BEGIN
            INSERT INTO observed VALUES (
                EXISTS (SELECT FROM pg_prepared_statements WHERE name LIKE 'refql_%'),
                position(' AND t."k""ey" IN (' in current_query()) > 0);
            RETURN NULL;
        END $$)"));
    require(db.execute("CREATE TRIGGER observe_edit AFTER UPDATE ON public.edit "
                       "FOR EACH STATEMENT EXECUTE FUNCTION public.observe_edit()"));
    std::vector<edit> rows;
    for (int i = 1; i <= 130; ++i)
        rows.push_back({i, i, std::to_string(i)});
    auto check = [&](int groups, bool filtered) {
        auto result = require(db.execute(std::string("DELETE FROM observed WHERE named = ")
            + (groups > 1 ? "true" : "false") + " AND filtered = " + (filtered ? "true" : "false")
            + " RETURNING *"));
        CHECK(result.row_count() == groups);
        CHECK(require(db.execute("SELECT FROM observed")).row_count() == 0);
    };
    CHECK(require(refql::update_many(db, rows)) == 4);
    check(2, false);
    CHECK(require(refql::update_many(db, rows, key_prefilter{})) == 4);
    check(2, true);
    CHECK(require(refql::update_many(db, rows, batch_size{} | key_prefilter{})) == 4);
    check(1, true);
    CHECK(require(refql::update_many(db, std::span(rows).first(1), key_prefilter{})) == 1);
    check(1, false);
    require(db.execute("DROP TRIGGER observe_edit ON public.edit"));
}

void reuse(db_type& db)
{
    constexpr auto options = key_prefilter{} | batch_size{3};
    edit rows[]{{42, 4, "four"}, {2, 2, "two"}, {3, 3, "three"}, {5, 5, "miss"}, {{}, 1, "one"}};
    CHECK(require(refql::update_many(db, std::span(rows).first(0), options)) == 0);
    CHECK(!refql::prepare_update_many<edit>(db, 0, options));
    CHECK(!refql::update_many(db, rows, key_prefilter{} | batch_size{0}));
    auto plan = require(refql::prepare_update_many<edit>(db, 5, options));
    auto shapes = require(db.execute(R"SQL(SELECT FROM pg_prepared_statements WHERE name LIKE 'refql_%'
        AND ((cardinality(parameter_types) = 9 AND statement LIKE '% AND t."k""ey" IN ($3, $6, $9)')
          OR (cardinality(parameter_types) = 6 AND statement LIKE '% AND t."k""ey" IN ($3, $6)')))SQL"));
    CHECK(shapes.row_count() == 2);
    CHECK(!plan.execute(std::span(rows).first(4)));
    rows[4].id = 4;
    CHECK(!plan.execute(rows));
    CHECK(require(refql::find<edit>(db, 4))->value == 4);
    rows[4].id = 1;
    require(db.execute("SAVEPOINT before_edit"));
    rows[4].label = "four";
    auto failed = plan.execute(rows);
    CHECK(!failed && failed.error().sqlstate == "23505");
    require(db.execute("ROLLBACK TO before_edit"));
    CHECK(require(refql::find<edit>(db, 4))->value == 4);
    rows[4].label = "one";
    CHECK(require(plan.execute(rows)) == 4);
    CHECK(!require(refql::find<edit>(db, 1))->value);
    CHECK(require(refql::find<edit>(db, 4))->value == 42);
    rows[0].value = 7;
    rows[3].id = 9;
    CHECK(require(plan.execute(rows)) == 4);
    CHECK(require(refql::find<edit>(db, 4))->value == 7);
}

} // namespace

int main()
{
    auto db = test::open();
    auto tx = require(db.begin_transaction());
    require(refql::create_table<edit>(db));
    require(db.execute("INSERT INTO public.edit (value, label) SELECT i, 'old' || i FROM generate_series(1,4) i"));
    dispatch(db);
    reuse(db);
    require(tx.rollback());
}
