#ifdef DB_sqlite
#include "../sqlite/check.hpp"
#include <refql/sqlite/pmr.hpp>
namespace driver = refql::sqlite;
#else
#include "../postgres/check.hpp"
#include <refql/postgres/pmr.hpp>
namespace driver = refql::postgres;
#endif
#include <refql/pmr.hpp>

namespace {
using test::require;
using issue = refql::schema_issue_kind;

struct product
{
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"part number"}]] std::string sku;
    int warehouse;
    std::optional<int> price;
    std::optional<int> deleted;
};

constexpr auto sku = refql::field<^^product::sku>;
constexpr auto warehouse = refql::field<^^product::warehouse>;
constexpr auto price = refql::field<^^product::price>;
constexpr auto deleted = refql::field<^^product::deleted>;
constexpr auto normalized = refql::schema_expr<[] { return refql::lower(sku); }>;
constexpr auto active = refql::schema_expr<[] { return deleted.is_null(); }>;
constexpr auto cheap = refql::schema_expr<[] { return price < 10; }>;
static_assert(!std::same_as<decltype(cheap), decltype(refql::schema_expr<[] { return price < 20; }>)>);

consteval auto schema_of(std::type_identity<product>)
{
    return refql::schema{
        refql::check{"valid\"price", price > 0},
        refql::check{"valid_warehouse", warehouse >= 0},
        refql::check{"valid_sku", sku != "O'Brien"},
        refql::check{"valid_deleted", deleted > -1},
        refql::index{"live_sku", warehouse.ascending(), normalized.descending()}.unique().where(active),
        refql::index{"cheap", price}.where(cheap),
        refql::index{"normalized", refql::lower(sku)},
        refql::index{"adjusted", refql::schema_expr<[] { return price + 1; }>}
    };
}

void validate(auto& db)
{
    auto report = require(refql::validate_table<product>(db));
    for (auto& i : report.issues)
        std::cerr << int(i.kind) << ' ' << i.column << " expected " << i.expected << " got " << i.actual << '\n';
    CHECK(report.valid());
}

void catalog(auto& db)
{
    auto checks = require(refql::inspect_checks<product>(db));
    CHECK(checks.size() == 4);
    for (auto& check : checks) CHECK(check.predicate && check.validated && check.name);
    auto indexes = require(refql::inspect_indexes(db, "product"));
    auto i = std::ranges::find(indexes, std::string("live_sku"), &refql::inspected_index::name);
    CHECK(i != indexes.end() && i->partial && i->unique && i->supported);
    CHECK(i->predicate && *i->predicate && i->terms.size() == 2);
    CHECK(i->terms[0].column == "warehouse" && i->terms[1].expression && *i->terms[1].expression);
    CHECK(i->terms[1].order == refql::index_order::descending);
}

void queries(auto& db, auto& tx)
{
    require(refql::insert(db, product{1, "Book", 1, 8, {}}));
    require(refql::insert(db, product{2, "BOOK", 1, {}, 1}));
    require(refql::insert(db, product{3, "Bag", 2, 15, {}}));
    auto reject = [&](product row) {
        auto mark = require(tx.make_savepoint());
        CHECK(!refql::insert(db, row));
        require(mark.rollback());
        require(mark.commit());
    };
    reject({4, "BOOK", 1, 5, {}});
    reject({5, "invalid", 1, -1, {}});
    reject({6, "O'Brien", 1, 2, {}});

    auto query = [](std::string value) {
        return refql::select<product>().where(active && normalized == value).project(normalized);
    };
    auto q = query("book");
    auto plan = require(refql::prepare_select(db, q));
    CHECK(require(plan.execute(q)) == std::vector<std::string>{"book"});
    CHECK(require(plan.execute(query("bag"))).front() == "bag");
    CHECK(require(plan.execute(query("x' OR 1 = 1 --"))).empty());
    std::pmr::monotonic_buffer_resource arena;
    auto d = refql::dynamic_select<product>();
    d.where(active).where(normalized == "book").where(cheap);
    auto rows = require(refql::execute(db, d, refql::pmr::memory_resource{arena}));
    CHECK(rows.size() == 1 && rows.front().id == 1 && rows.front().sku.get_allocator().resource() == &arena);
    CHECK(require(refql::execute(db, refql::select<product>().where(cheap))).size() == 1);
    CHECK(require(refql::execute(db, refql::select<product>().where(
        refql::schema_expr<[] { return price < 20; }>))).size() == 2);
}

void drift(auto& db)
{
    require(db.execute("CREATE INDEX extra_search ON product(lower(\"part number\")) WHERE deleted IS NULL"));
    CHECK(!require(refql::validate_table<product>(db)).valid());
    CHECK(require(refql::validate_table<product>(db, refql::validation_mode::compatible)).valid());
    require(db.execute("CREATE UNIQUE INDEX extra_rule ON product(warehouse) WHERE deleted IS NULL"));
    CHECK(!require(refql::validate_table<product>(db, refql::validation_mode::compatible)).valid());
    require(db.execute("DROP INDEX live_sku"));
    require(db.execute(R"(CREATE INDEX live_sku ON product(warehouse DESC, upper("part number")) WHERE deleted IS NOT NULL)"));
    require(db.execute("DROP INDEX adjusted"));
    require(db.execute("CREATE INDEX adjusted ON product((1 + price))"));
    require(db.execute("DROP INDEX cheap"));
    for (auto mode : {refql::validation_mode::exact, refql::validation_mode::compatible}) {
        auto report = require(refql::validate_table<product>(db, mode));
        for (auto kind : {issue::missing_index, issue::index_expression_mismatch, issue::index_order_mismatch,
                          issue::index_predicate_mismatch, issue::index_uniqueness_mismatch})
            CHECK(std::ranges::contains(report.issues, kind, &refql::schema_issue::kind));
        CHECK(std::ranges::contains(report.issues, std::string("adjusted"), &refql::schema_issue::column));
    }
    require(db.execute("DROP TABLE product"));
    require(db.execute(R"(CREATE TABLE product(id INTEGER PRIMARY KEY, "part number" TEXT NOT NULL,
        warehouse INTEGER NOT NULL, price INTEGER, deleted INTEGER,
        CONSTRAINT valid_warehouse CHECK (warehouse > 0), CHECK (price < 100)))"));
    auto report = require(refql::validate_table<product>(db, refql::validation_mode::compatible));
    for (auto kind : {issue::missing_check, issue::unexpected_check, issue::check_mismatch})
        CHECK(std::ranges::contains(report.issues, kind, &refql::schema_issue::kind));
}
} // namespace

int main()
{
#ifdef DB_sqlite
    auto db = require(driver::connection::open(":memory:"));
#else
    auto db = test::open();
#endif
    auto tx = require(db.begin_transaction());
    require(refql::create_table<product>(db));
    validate(db);
    catalog(db);
#ifdef DB_sqlite
    require(db.execute("PRAGMA ignore_check_constraints = ON"));
    CHECK(!require(refql::validate_table<product>(db)).valid());
    require(db.execute("PRAGMA ignore_check_constraints = OFF"));
#else
    require(db.execute("ALTER TABLE product ADD CONSTRAINT extra CHECK (warehouse > 0) NOT VALID"));
    auto checks = require(refql::inspect_checks(db, "product"));
    CHECK(std::ranges::any_of(checks, [](const auto& c) { return !c.validated; }));
    require(db.execute("ALTER TABLE product DROP CONSTRAINT extra"));
#endif
    queries(db, tx);
    drift(db);
    require(tx.rollback());
}
