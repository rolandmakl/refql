#include "check.hpp"

using namespace refql::postgres;
using test::require;

void copy(connection& db)
{
    object_name target{"m16_transfer", "pg_temp"};
    require(db.execute("CREATE TEMP TABLE m16_transfer(id int PRIMARY KEY, label text)"));
    copy_options csv{copy_format::csv, true, {"label", "id"}};
    using chunk = refql::result<std::optional<std::string>>;
    auto source = [&, i = 0]() mutable -> chunk {
        CHECK(!db.close() && !db.execute("SELECT 1"));
        if (!i++)
            return "label,id\n\"hello,\n";
        if (i == 2)
            return "world\",1\n,2\n";
        return std::nullopt;
    };
    CHECK(!copy_from(db, target, source, csv));
    auto tx = require(db.begin_transaction());
    CHECK(require(copy_from(db, target, source, csv)) == 2);
    std::string bytes;
    auto sink = [&](std::string_view s) -> refql::result<void> {
        CHECK(!tx.commit() && !db.execute("SELECT 1"));
        bytes += s;
        return {};
    };
    CHECK(require(copy_to(db, target, sink, csv)) == 2);
    CHECK(bytes.starts_with("label,id\n") && bytes.find("hello,\nworld") != bytes.npos);
    bytes.clear();
    CHECK(!copy_to(db, target, sink, {copy_format::binary, true}));
    CHECK(require(copy_to(db, target, sink, {copy_format::binary})) == 2);
    CHECK(bytes.starts_with("PGCOPY") && bytes.find('\0') != bytes.npos);
    require(db.execute("TRUNCATE m16_transfer"));
    auto binary = [&]() -> chunk {
        if (bytes.empty())
            return std::nullopt;
        return std::exchange(bytes, {});
    };
    CHECK(require(copy_from(db, target, binary, {copy_format::binary})) == 2);
    auto stopped = copy_to(db, target, [](auto) -> refql::result<void> { return codec_error("stop"); });
    CHECK(!stopped && stopped.error().message == "stop" && db.execute("SELECT 1"));
    try {
        require(copy_to(db, target, [](auto) -> refql::result<void> { throw 42; }));
        CHECK(false);
    } catch (int) {}
    CHECK(db.execute("SELECT 1"));
    auto mark = require(tx.make_savepoint());
    auto bad = copy_from(db, target, []() -> chunk { return codec_error("bad input"); });
    CHECK(!bad && bad.error().message == "bad input");
    require(mark.rollback());
    auto dup = copy_from(db, target, source, csv);
    CHECK(!dup && is_unique_violation(dup.error()));
    require(mark.rollback());
    require(mark.commit());
    CHECK(require(db.execute("SELECT * FROM m16_transfer")).row_count() == 2);
    require(tx.rollback());
}

void pipeline(connection& db)
{
    std::vector<pipeline_command> batch;
    batch.push_back({"INSERT INTO m16_transfer VALUES ($1,$2)", require(parameters(1, std::string("abc")))});
    batch.push_back({"select label FROM m16_transfer WHERE id=$1", require(parameters(1))});
    batch.push_back({"UPDATE m16_transfer SET label='def' RETURNING label"});
    batch.push_back({"SELECT $1::text", require(parameters(std::string(500000, 'x')))});
    batch.push_back({"SELECT 123::int"});
    CHECK(!execute_pipeline(db, batch));
    auto tx = require(db.begin_transaction());
    CHECK(!execute_pipeline(db, batch, {0}));
    CHECK(require(execute_pipeline(db, {})).empty());
    for (auto sql : {"COMMIT", "COPY m16_transfer FROM STDIN", "", "  BEGIN"}) {
        pipeline_command invalid[] = {{"DELETE FROM m16_transfer"}, {sql}};
        CHECK(!execute_pipeline(db, invalid));
    }
    auto rows = require(execute_pipeline(db, batch, {2}));
    CHECK(rows.size() == 5 && require(rows[0].affected_rows()) == 1);
    auto label = [&](int i) { return require(read_value<std::string>(require(rows[i].row(0)), 0)); };
    CHECK(label(1) == "abc" && label(2) == "def" && label(3).size() == 500000);
    CHECK(require(read_value<int>(require(rows[4].row(0)), 0)) == 123);
    auto point = require(tx.make_savepoint());
    pipeline_command errors[] = {{"SELECT 1"}, {"INSERT INTO m16_transfer VALUES(1,'dup')"},
                                 {"SELECT 1/0"}, {"DELETE FROM m16_transfer"}};
    auto failed = execute_pipeline(db, errors, {3});
    CHECK(!failed && is_unique_violation(failed.error()));
    CHECK(failed.error().operation == "pipeline" && failed.error().message.starts_with("input 1:"));
    CHECK(!tx.commit());
    require(point.rollback());
    require(point.commit());
    CHECK(require(db.execute("SELECT * FROM m16_transfer")).row_count() == 1);
    require(tx.rollback());
    CHECK(label(1) == "abc");
}

int main()
{
    auto db = test::open();
    copy(db);
    pipeline(db);
    require(db.close());
}
