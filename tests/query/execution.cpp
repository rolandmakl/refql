#include <refql/query.hpp>
#include "../sqlite/check.hpp"

#include <limits>

using refql::field;
using refql::sqlite::connection;
using test::require;

namespace {

// Keyless data with a renamed table, a quoted identifier and a transient field.
struct [[=refql::table{"group"}]] person
{
    [[=refql::transient{}]] std::string_view cache = "fresh";
    [[=refql::column{"age\"years"}]] std::optional<int> age;
    std::string name;
    bool active;
    bool operator==(const person&) const = default;
};

constexpr auto age = field<^^person::age>;
constexpr auto name = field<^^person::name>;
constexpr auto active = field<^^person::active>;

struct trace
{
    std::vector<std::string> statements;
    std::vector<std::string> expanded;

    static int capture(unsigned, void* context, void* stmt, void*)
    {
        auto& self = *static_cast<trace*>(context);
        auto* handle = static_cast<sqlite3_stmt*>(stmt);
        self.statements.emplace_back(sqlite3_sql(handle));
        auto* sql = sqlite3_expanded_sql(handle);
        CHECK(sql != nullptr);
        self.expanded.emplace_back(sql);
        sqlite3_free(sql);
        return 0;
    }
};

auto saved_query(int minimum, std::string excluded, int count, int first)
{
    auto filter = age >= minimum && (name != std::string_view(excluded) || !(active == true));
    return refql::select<person>().offset(first).where(filter).limit(count)
        .order_by(age.descending(), name.ascending());
}

std::vector<person> reference(connection& db, int minimum, std::string_view excluded,
                              int count, int first)
{
    auto stmt = require(db.prepare(R"(SELECT "age""years", name, active FROM "group"
        WHERE "age""years" >= ? AND (name <> ? OR NOT (active = 1))
        ORDER BY "age""years" DESC, name ASC LIMIT ? OFFSET ?)"));
    require(stmt.bind(1, minimum));
    require(stmt.bind(2, excluded));
    require(stmt.bind(3, count));
    require(stmt.bind(4, first));
    std::vector<person> rows;
    while (auto row = require(stmt.step()))
        rows.push_back(require(refql::sqlite::read_record<person>(*row)));
    return rows;
}

void shape_and_binding(connection& db)
{
    auto expected = reference(db, 18, "Bob", 2, 1);
    auto other = reference(db, 24, "Ada", 3, 0);
    CHECK(expected.size() == 2 && !other.empty() && expected != other);
    trace log;
    CHECK(sqlite3_trace_v2(db.handle(), SQLITE_TRACE_STMT, trace::capture, &log) == SQLITE_OK);
    auto first = saved_query(18, "Bob", 2, 1);
    auto second = saved_query(24, "Ada", 3, 0);
    auto moved = std::move(first);
    CHECK(!refql::execute(db, moved.limit(-1)));
    CHECK(log.statements.empty());
    CHECK(require(refql::execute(db, moved)) == expected);
    CHECK(require(refql::execute(db, second)) == other);
    CHECK(require(refql::execute(db, moved)) == expected);
    CHECK(sqlite3_trace_v2(db.handle(), 0, nullptr, nullptr) == SQLITE_OK);
    CHECK(log.statements.size() == 3 && log.statements[0] == log.statements[1]);
    CHECK(log.statements[1] == log.statements[2]);
    CHECK(log.statements[0].contains("LIMIT ?4 OFFSET ?5"));
    CHECK(!log.statements[0].contains("Bob"));
    CHECK(log.expanded[0].contains(">= 18") && log.expanded[0].contains("<> 'Bob'"));
    CHECK(log.expanded[0].contains("LIMIT 2 OFFSET 1"));
    CHECK(log.expanded[1].contains("LIMIT 3 OFFSET 0"));
}

void predicates(connection& db)
{
    const auto base = refql::select<person>();
    auto count = [&](auto filter) { return require(refql::execute(db, base.where(filter))).size(); };
    CHECK(require(refql::execute(db, base)).size() == 5);
    CHECK(count(age.is_null()) == 1 && count(age == std::nullopt) == 1);
    CHECK(count(age.is_not_null()) == 4 && count(age != std::nullopt) == 4);
    CHECK(count(!(age == 30)) == 2); // SQL UNKNOWN stays UNKNOWN under NOT.
    CHECK(count(age < 30) == 2 && count(age <= 30) == 4);
    CHECK(count(age > 30) == 0 && count(age != 20) == 3);
    CHECK(count(age == std::nullopt || (name == "Ada" && age >= 30)) == 2);
    auto either = base.where(age.is_null() || age == 30).where(active == true);
    CHECK(require(refql::execute(db, either)).size() == 2);
    auto ordered = base.order_by(age.descending()).order_by(name.ascending());
    auto rows = require(refql::execute(db, ordered.offset(1)));
    CHECK(rows.size() == 4 && rows[0].name == "Bob" && rows.back().name == "Chris");
    CHECK(require(refql::execute(db, ordered.limit(0))).empty());
    CHECK(require(refql::execute(db, ordered.limit(1).limit(2))).size() == 2);
    CHECK(!refql::execute(db, ordered.limit(-1)));
    CHECK(!refql::execute(db, ordered.offset(std::numeric_limits<std::uint64_t>::max())));
}

void ownership(connection& db)
{
    std::string text = "Ada";
    auto filter = name == text;
    text = "Bob";
    auto base = refql::select<person>().where(filter);
    CHECK(require(refql::execute(db, base)).at(0).name == "Ada");

    std::string attack = "' OR 1=1; DROP TABLE \"group\"; --";
    auto saved = refql::select<person>().where(name == std::move(attack));
    CHECK(require(refql::execute(db, saved)).empty());
    CHECK(require(refql::execute(db, base)).size() == 1);

    auto stmt = require(db.prepare(R"(INSERT INTO "group" VALUES(NULL, ?, 0))"));
    require(stmt.bind(1, std::string_view("x\0y", 3)));
    require(stmt.execute());
    auto exact = refql::select<person>().where(name == "x\0y");
    CHECK(require(refql::execute(db, exact)).at(0).name == std::string("x\0y", 3));
}

struct reading { double value; };

struct sample
{
    std::chrono::sys_seconds time;
    std::vector<std::byte> bytes;
};

void codecs(connection& db)
{
    require(refql::create_table<sample>(db));
    require(db.execute("INSERT INTO sample VALUES (100, x'00ff'), (200, x'00ff'), (200, x'ff')"));
    auto bytes = std::vector{std::byte{0}, std::byte{255}};
    auto since = std::chrono::sys_seconds{std::chrono::seconds{150}};
    auto query = refql::select<sample>().where(refql::field<^^sample::time> >= since
                                              && refql::field<^^sample::bytes> == bytes);
    bytes.clear();
    auto rows = require(refql::execute(db, query));
    CHECK(rows.size() == 1 && rows[0].time.time_since_epoch().count() == 200);
}

void failures(connection& db)
{
    auto all = refql::select<reading>();
    CHECK(!refql::execute(db, all)); // No table.
    require(refql::create_table<reading>(db));
    auto invalid = all.where(field<^^reading::value> == std::numeric_limits<double>::infinity());
    CHECK(!refql::execute(db, invalid)); // Binding failed.
    // Preparation never binds the prototype. Both failed binds must release
    // the statement before a fresh execution.
    auto prepared = require(refql::prepare_select(db, invalid));
    CHECK(!prepared.stream(invalid) && !prepared.execute(invalid));
    require(db.execute("INSERT INTO reading VALUES(1.0), ('bad')"));
    auto valid = all.where(field<^^reading::value> == 1.0);
    CHECK(require(prepared.execute(valid)).size() == 1);
    auto result = refql::execute(db, all);
    CHECK(!result && result.error().code == SQLITE_MISMATCH);
}

} // namespace

int main()
{
    auto db = require(connection::open(":memory:"));
    require(refql::create_table<person>(db));
    require(db.execute(R"(INSERT INTO "group" VALUES
        (30,'Bob',1), (30,'Ada',1), (NULL,'Chris',0), (20,'Dan',0), (24,'Eve',1))"));
    shape_and_binding(db);
    predicates(db);
    ownership(db);
    codecs(db);
    failures(db);
}
