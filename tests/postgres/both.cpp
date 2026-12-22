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
concept ordered_backend = requires(DB& db, std::vector<sample>& rows, Policy options) {
    refql::insert_many(db, rows, options);
};
static_assert(!ordered_backend<refql::sqlite::connection>);
static_assert(ordered_backend<refql::postgres::connection>);

using pipeline_options = refql::policy_set<refql::postgres::pipelined>;
static_assert(!ordered_backend<refql::sqlite::connection, pipeline_options>);
static_assert(ordered_backend<refql::postgres::connection, pipeline_options>);

using copy_options = decltype(refql::without_keys | refql::postgres::binary_copy{});
static_assert(!ordered_backend<refql::sqlite::connection, copy_options>);
static_assert(ordered_backend<refql::postgres::connection, copy_options>);

using rowid_options = refql::policy_set<refql::sqlite::rowid_keys>;
static_assert(ordered_backend<refql::sqlite::connection, rowid_options>);
static_assert(!ordered_backend<refql::postgres::connection, refql::sqlite::rowid_keys>);
static_assert(!ordered_backend<refql::postgres::connection, rowid_options>);

template<class DB, class Policy = refql::postgres::chunked>
concept chunk_backend = requires(DB& db, Policy options) {
    refql::stream(db, refql::select<sample>(), options);
    refql::for_each_view(db, refql::select<sample>(), [](const auto&) {}, options);
};

static_assert(chunk_backend<refql::postgres::connection>);
static_assert(!chunk_backend<refql::sqlite::connection>);

using wait_options = decltype(refql::postgres::chunked{} | refql::postgres::active_wait{});
static_assert(chunk_backend<refql::postgres::connection, wait_options>);
static_assert(!chunk_backend<refql::sqlite::connection, wait_options>);
static_assert(!ordered_backend<refql::postgres::connection, wait_options>);

using lateral = refql::postgres::lateral_lookup;

template<class DB, class Policy>
concept lookup_backend = requires(DB& db, std::vector<std::int64_t>& keys, Policy options) {
    refql::find_many<sample>(db, keys, options);
    refql::prepare_find_many<sample>(db, keys.size(), options);
};

static_assert(lookup_backend<refql::postgres::connection, lateral>);
static_assert(!lookup_backend<refql::sqlite::connection, lateral>);
static_assert(!lookup_backend<refql::sqlite::connection, decltype(refql::batch_size{} | lateral{})>);
static_assert(!ordered_backend<refql::postgres::connection, lateral>);

using prefilter = refql::postgres::key_prefilter;

template<class DB, class Policy>
concept update_backend = requires(DB& db, std::vector<sample>& rows, Policy options) {
    refql::update_many(db, rows, options);
    refql::prepare_update_many<sample>(db, rows.size(), options);
};

static_assert(update_backend<refql::postgres::connection, prefilter>);
static_assert(!update_backend<refql::sqlite::connection, prefilter>);
static_assert(!update_backend<refql::sqlite::connection, decltype(prefilter{} | refql::batch_size{})>);
static_assert(!ordered_backend<refql::postgres::connection, prefilter>);
static_assert(!lookup_backend<refql::postgres::connection, prefilter>);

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
