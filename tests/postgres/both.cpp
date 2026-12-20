#include "check.hpp"
#include <refql/sqlite.hpp>
#include <refql/crud.hpp>
#include <refql/query.hpp>

struct sample
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    std::string name;
    std::optional<bool> active;
    std::chrono::sys_seconds created;
    std::vector<std::byte> bytes;
    bool operator==(const sample&) const = default;
};

template<class DB, class Policy = refql::postgres::pipelined>
concept pipeline_backend = requires(DB& db, std::vector<sample>& rows, Policy options) {
    refql::insert_many(db, rows, options);
};
static_assert(!pipeline_backend<refql::sqlite::connection>);
static_assert(pipeline_backend<refql::postgres::connection>);

using pipeline_options = refql::policy_set<refql::postgres::pipelined>;
static_assert(!pipeline_backend<refql::sqlite::connection, pipeline_options>);
static_assert(pipeline_backend<refql::postgres::connection, pipeline_options>);

int main()
{
    using test::require;
    auto sqlite = require(refql::sqlite::connection::open(":memory:"));
    auto postgres = test::open();
    auto tx = require(postgres.begin_transaction());
    auto query = refql::select<sample>().where(refql::field<^^sample::active> == false);
    auto run = [&](auto& db) {
        require(refql::create_table<sample>(db));
        CHECK(require(refql::validate_table<sample>(db)).valid());
        require(refql::insert(db, sample{0, "Test", false, {}, {std::byte{1}, std::byte{0}}}));
        return require(refql::execute(db, query));
    };
    auto expected = run(sqlite);
    CHECK(expected.size() == 1 && run(postgres) == expected);
}
