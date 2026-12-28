#ifndef REFQL_TEST_COMPOSITE_H
#define REFQL_TEST_COMPOSITE_H

#include <refql/crud.hpp>
#include <refql/query.hpp>

namespace composite {

struct [[=refql::composite_primary_key{"team id", "user_id"},
         =refql::composite_unique{"team id", "alias"}]] membership
{
    std::string user_id;
    int level;
    [[=refql::column{"team id"}]] int team;
    std::optional<std::string> alias;
    bool operator==(const membership&) const = default;
};

struct [[=refql::composite_foreign_key{
    refql::link{"team", ^^membership::team}, refql::link{"member", ^^membership::user_id}}
    .on_delete(refql::referential_action::cascade).on_update(refql::referential_action::cascade)]] grant_record
{
    [[=refql::primary_key{}]] int id;
    int team;
    std::string member;
};

struct [[=refql::composite_foreign_key{
    refql::link{"team", ^^membership::team}, refql::link{"name", ^^membership::alias}}
    .on_delete(refql::referential_action::set_null)]] invitation
{
    [[=refql::primary_key{}]] int id;
    std::optional<int> team;
    std::optional<std::string> name;
};

struct [[=refql::sql_view{"grant_view"}, =refql::composite_references{
    refql::link{"team", ^^membership::team}, refql::link{"member", ^^membership::user_id}}]] grant_view
{
    int team;
    std::string member;
};

struct [[=refql::table{"membership"}, =refql::composite_primary_key{"user_id", "team id"},
         =refql::composite_unique{"alias", "team id"}]] reversed
{
    std::string user_id;
    int level;
    [[=refql::column{"team id"}]] int team;
    std::optional<std::string> alias;
};

struct [[=refql::table{"grant_record"}, =refql::composite_foreign_key{
    refql::link{"team", ^^membership::team}, refql::link{"member", ^^membership::user_id}}]] wrong_actions
{
    [[=refql::primary_key{}]] int id;
    int team;
    std::string member;
};

struct [[=refql::composite_primary_key{"a", "b", "c"}]] key_only { int c, b, a; };

using key = refql::key_type_t<membership>;
constexpr auto team = refql::field<^^membership::team>;
constexpr auto user = refql::field<^^membership::user_id>;
constexpr auto alias = refql::field<^^membership::alias>;
constexpr auto level = refql::field<^^membership::level>;
constexpr auto child = refql::field<^^grant_record::team>;
constexpr auto member = refql::field<^^grant_record::member>;
constexpr auto id = refql::field<^^grant_record::id>;
constexpr auto role = refql::source<grant_record, struct grant_role>;
constexpr auto grant_id = refql::source<grant_record>.column<^^grant_record::id>();
constexpr auto fk = refql::relationship_of<^^grant_record::team, ^^grant_record::member>;

template<class... F>
concept target = requires(F... fields) { refql::upsert(membership{}, fields...); };

template<class F, class V>
concept assignable = requires(F f, V value) { refql::update<membership>().set(f, value); };

template<class T, class DB>
concept updatable = requires(T object, DB& db) { refql::update(db, object); };

static_assert(!assignable<decltype(team), int> && !assignable<decltype(user), std::string>);
static_assert(std::same_as<key, refql::composite_key<membership>>);
static_assert(!std::constructible_from<key, long long, std::string>);
static_assert(!std::constructible_from<key, int>);
static_assert(std::same_as<refql::key_type_t<grant_record>, int>);
static_assert(target<decltype(team), decltype(user)> && target<decltype(team), decltype(alias)>);
static_assert(!target<decltype(team)> && !target<decltype(user), decltype(team)>);
static_assert(!target<decltype(child), decltype(user)>);
static_assert(refql::entity_descriptor<grant_view>::relationships.front().logical);

void schema(auto& db)
{
    using test::require;
    require(refql::create_table<membership>(db));
    require(refql::create_table<grant_record>(db));
    require(refql::create_table<invitation>(db));
    CHECK(require(refql::validate_table<membership>(db)).valid());
    CHECK(require(refql::validate_table<grant_record>(db)).valid());
    CHECK(require(refql::validate_table<invitation>(db)).valid());
    for (auto mode : {refql::validation_mode::exact, refql::validation_mode::compatible}) {
        auto wrong = require(refql::validate_table<reversed>(db, mode));
        CHECK(std::ranges::contains(wrong.issues, refql::schema_issue_kind::primary_key_mismatch, &refql::schema_issue::kind));
        CHECK(std::ranges::contains(wrong.issues, refql::schema_issue_kind::unique_mismatch, &refql::schema_issue::kind));
        CHECK(!require(refql::validate_table<wrong_actions>(db, mode)).valid());
    }
    auto columns = require(refql::inspect_primary_key<membership>(db));
    CHECK((columns == std::vector<std::string>{"team id", "user_id"}));
    auto indexes = require(refql::inspect_indexes<membership>(db));
    CHECK(std::ranges::any_of(indexes, [](const auto& i) {
        return i.unique && !i.primary && i.terms.size() == 2
            && i.terms[0].column == "team id" && i.terms[1].column == "alias";
    }));
    auto refs = require(refql::inspect_foreign_keys<grant_record>(db));
    CHECK(refs.size() == 1 && refs.front().columns.size() == 2);
    CHECK(refs.front().target_columns[0] == "team id" && refs.front().target_columns[1] == "user_id");
}

void joins(auto& db)
{
    using test::require;
    using refql::execute;
    constexpr auto parent = refql::source<membership>;
    constexpr auto grants = refql::source<grant_record>;
    require(refql::insert(db, grant_record{1, 1, "b"}));
    require(refql::insert(db, grant_record{2, 2, "a"}));
    auto verify = [&](auto q) {
        auto query = q.order_by(id.ascending()).project(level);
        CHECK((require(execute(db, query)) == std::vector{12, 21}));
    };
    verify(refql::select<grant_record>().inner_join(parent, fk));
    verify(refql::select<membership>().inner_join(grants, fk));
    verify(refql::dynamic_select<grant_record>().inner_join(parent, fk));
    verify(refql::select<grant_record>().inner_join(parent, child == team && member == user));
    verify(refql::dynamic_select<grant_record>().inner_join(parent, child == team && member == user));
    auto scoped = refql::select(role).inner_join(parent,
        role.relationship<^^grant_record::team, ^^grant_record::member>());
    CHECK(require(execute(db, scoped.project(level))).size() == 2);
    auto self = refql::select(grants).inner_join(role, grants.column<^^grant_record::team>() == role.column<^^grant_record::team>()
        && grants.column<^^grant_record::member>() == role.column<^^grant_record::member>());
    CHECK(require(execute(db, self.project(grant_id))).size() == 2);
    require(db.execute("CREATE VIEW grant_view AS SELECT team, member FROM grant_record"));
    constexpr auto logical = refql::relationship_of<^^grant_view::team, ^^grant_view::member>;
    auto view = refql::select<grant_view>().inner_join(parent, logical);
    CHECK(require(execute(db, view.project(level))).size() == 2);
    auto outer = refql::select<membership>().left_join(grants, fk).project(id);
    auto matches = require(execute(db, outer));
    CHECK(matches.size() == 4 && std::ranges::count(matches, std::optional<int>{}) == 2);
    const std::array conditions{refql::join_condition{"team", "team id"}, refql::join_condition{"member", "user_id"}};
    auto runtime = refql::dynamic_select<grant_record>();
    verify(require(runtime.inner_join(parent, conditions)));

    // The first join has two ON terms. The next join makes even a
    // required invitation ID nullable for the team without invitations.
    constexpr auto invitations = refql::source<invitation>;
    constexpr auto invited_team = refql::field<^^invitation::team>;
    constexpr auto invitation_id = refql::field<^^invitation::id>;
    auto verify_order = [&](auto joined) {
        using ids = std::vector<std::optional<int>>;
        auto copy = joined;
        auto ascending = copy.order_by(invitation_id.ascending()).project(invitation_id);
        CHECK(require(execute(db, ascending)) == (ids{std::nullopt, 1}));
        auto descending = joined.order_by(invitation_id.descending()).project(invitation_id);
        auto plan = require(refql::prepare_select(db, descending));
        CHECK(require(plan.execute(descending)) == (ids{1, std::nullopt}));
    };
    verify_order(refql::select<grant_record>().inner_join(parent, fk)
                     .left_join(invitations, team == invited_team));
    auto by_member = require(runtime.inner_join(parent, conditions));
    verify_order(require(by_member.left_join(invitations, "team id", "team")));

    auto resolved = std::array{
        std::pair{require(runtime.resolve("team")), require(refql::dynamic_field<membership>::resolve("team id"))},
        std::pair{require(runtime.resolve("member")), require(refql::dynamic_field<membership>::resolve("user_id"))}};
    verify(require(runtime.inner_join(parent, resolved)));
    CHECK(!runtime.inner_join(parent, std::array{refql::join_condition{"team", "user_id"}}));
    CHECK(!runtime.inner_join(parent, std::array{refql::join_condition{"team", "team"}}));
    CHECK(!runtime.inner_join(parent, std::array<refql::join_condition, 0>{}));
    auto q = require(runtime.left_join(parent, conditions)).project(level);
    auto prepared = require(refql::prepare_select(db, q));
    CHECK(require(prepared.execute(q)).size() == 2);
    CHECK(!prepared.execute(require(runtime.left_join(parent, "team", "team id")).project(level)));
}

void run(auto& db)
{
    using test::require;
    using refql::execute;
    auto tx = require(db.begin_transaction());
    schema(db);
    static_assert(!updatable<key_only, decltype(db)>);
    require(refql::create_table<key_only>(db));
    auto three = require(refql::insert(db, key_only{3, 2, 1}));
    CHECK(three == refql::make_key<key_only>(1, 2, 3));
    CHECK(require(refql::find<key_only>(db, three))->c == 3);
    CHECK(require(refql::erase<key_only>(db, three)) == 1);
    auto change_team = refql::dynamic_update<membership>();
    auto change_user = refql::dynamic_update<membership>();
    CHECK(!change_team.set("team id", 2));
    CHECK(!change_user.set("user_id", "oops"));
    membership original{"a", 11, 1, "alice"};
    auto put = require(refql::prepare_insert<membership>(db));
    auto get = require(refql::prepare_find<membership>(db));
    auto set = require(refql::prepare_update<membership>(db));
    auto remove = require(refql::prepare_erase<membership>(db));
    auto a = require(put.execute(original));
    CHECK(a == refql::make_key<membership>(1, "a") && a == refql::key_of(original));
    CHECK(a.template get<0>() == 1 && a.template get<1>() == "a");
    CHECK(require(get.execute(a)) == original);
    struct convertible {
        operator key() const { return key{1, "a"}; }
    };
    CHECK(require(get.execute(convertible{})) == original);
    std::vector<membership> rows{{"b", 12, 1, {}}, {"a", 21, 2, {}}, {"b", 22, 2, {}}};
    auto input = require(refql::prepare_insert_many<membership>(db, rows.size(), refql::batch_size{2}));
    auto keys = require(input.execute(rows));
    CHECK(keys.size() == rows.size());
    for (std::size_t i = 0; i < keys.size(); ++i)
        CHECK(keys[i] == refql::key_of(rows[i]));
    std::vector<key> wanted{keys[1], key{9, "a"}, a, keys[1], keys[0]};
    auto lookup = require(refql::prepare_find_many<membership>(db, wanted.size(), refql::batch_size{2}));
    auto found = require(lookup.execute(wanted));
    CHECK(found.size() == wanted.size() && found[0] == rows[1] && !found[1] && found[2] == original);
    CHECK(found[3] == found[0] && found[4] == rows[0]);
    CHECK(require(refql::find_many<membership>(db, wanted)) == found);
    require(refql::insert(db, invitation{1, 1, "alice"}));
    joins(db);
    require(db.execute(R"(UPDATE membership SET user_id = 'z' WHERE "team id" = 1 AND user_id = 'b')"));
    CHECK(require(refql::find<grant_record>(db, 1))->member == "z");
    require(db.execute(R"(UPDATE membership SET user_id = 'b' WHERE "team id" = 1 AND user_id = 'z')"));
    auto check_page = [&](const auto& pages) {
        auto ordered = require(execute(db, pages));
        CHECK(ordered.size() == 4);
        for (std::size_t i = 0; i < ordered.size(); ++i)
            CHECK(std::ranges::equal(require(execute(db, pages.after(ordered[i]))), std::span(ordered).subspan(i + 1)));
    };
    check_page(refql::select<membership>().keyset());
    check_page(require(refql::dynamic_select<membership>().keyset()));
    auto partial = refql::select<membership>().order_by(team.descending(), alias.ascending());
    check_page(partial.keyset());
    check_page(require(partial.dynamic().keyset()));
    original.level = 99;
    CHECK(require(set.execute(original)) == 1 && require(get.execute(a)) == original);
    CHECK(require(refql::find<membership>(db, keys[1])) == rows[1]);
    CHECK(require(execute(db, refql::upsert(original).do_nothing().returning(level))).empty());
    membership collision{"other", 101, 1, "alice"};
    CHECK(require(execute(db, refql::upsert(collision, team, alias).returning(user))) == std::vector<std::string>{"a"});
    auto conflict = require(refql::dynamic_upsert(collision, std::array{"team id", "alias"}));
    CHECK(require(execute(db, conflict.do_nothing())) == 0);
    CHECK(!refql::dynamic_upsert(original, "team id"));
    CHECK(!refql::dynamic_upsert(original, std::array{"alias", "team id"}));
    CHECK(!refql::dynamic_upsert(original, std::array{"team id", "team id"}));
    CHECK(!refql::dynamic_upsert(original, std::array{"team id", "bad"}));
    auto query = refql::dynamic_select<membership>();
    auto tokens = std::array{require(query.resolve("team id")), require(query.resolve("user_id"))};
    CHECK(require(execute(db, require(refql::dynamic_upsert(original, tokens)))) == 1);
    CHECK(require(remove.execute(a)) == 1 && !require(get.execute(a)));
    auto pending = require(refql::find<invitation>(db, 1));
    CHECK(pending && !pending->team && !pending->name);
    CHECK(!refql::update_many(db, std::array{rows[0], rows[0]}));
    CHECK(!refql::erase_many<membership>(db, wanted));
    for (auto& row : rows)
        row.level += 100;
    CHECK(require(refql::update_many(db, rows)) == 3);
    auto edit = require(refql::prepare_update_many<membership>(db, rows.size(), refql::batch_size{2}));
    CHECK(require(edit.execute(rows)) == 3);
    for (const auto& row : rows)
        CHECK(require(get.execute(refql::key_of(row))) == row);
    auto erase = require(refql::prepare_erase_many<membership>(db, 2));
    CHECK(require(erase.execute(std::span(keys).first(2))) == 2);
    CHECK(require(refql::list<grant_record>(db)).empty());
    CHECK(require(refql::erase<membership>(db, keys.back())) == 1);
    CHECK(require(refql::insert_many(db, rows, refql::without_keys)) == 3);
    CHECK(require(refql::erase_many<membership>(db, keys)) == 3);
    require(tx.rollback());
}

} // namespace composite

#endif // REFQL_TEST_COMPOSITE_H
