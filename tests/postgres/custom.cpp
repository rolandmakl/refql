#include "check.hpp"
#include <refql/crud.hpp>
#include <refql/query.hpp>

struct token
{
    std::string text;
};

template<>
struct refql::postgres::codec<token>
{
    static constexpr auto type = data_type::text;
    static result<std::string> encode(const token& value)
    {
        return codec<std::string>::encode(value.text);
    }
    static result<token> decode(std::string_view bytes)
    {
        if (bytes.empty())
            return codec_error("empty token");
        return token{std::string(bytes)};
    }
};

struct item
{
    [[=refql::primary_key{}]] int key;
    token code;
};

struct custom_key
{
    [[=refql::primary_key{}]] token key;
};

template<class T>
concept sized_keys = requires(refql::postgres::connection& db, std::vector<T>& rows) {
    refql::insert_many(db, rows, refql::batch_size{});
};
static_assert(!sized_keys<custom_key>);

struct duplicate
{
    int id;
    [[=refql::column{"id"}]] int different;
};

struct too_long
{
    [[=refql::column{"0123456789012345678901234567890123456789012345678901234567890123"}]]
    int value;
};

struct case_sensitive
{
    int id;
    int ID;
};

static_assert(!refql::postgres::mappable_record<duplicate>);
static_assert(!refql::postgres::mappable_record<too_long>);
static_assert(refql::postgres::mappable_record<case_sensitive>);

int main()
{
    using test::require;
    auto db = test::open();
    auto tx = require(db.begin_transaction());
    require(refql::create_table<item>(db));
    require(refql::insert(db, item{1, {"abc"}}));
    CHECK(require(refql::find<item>(db, 1))->code.text == "abc");
    require(refql::insert(db, item{2, {""}}));
    auto invalid = refql::find<item>(db, 2);
    CHECK(!invalid && invalid.error().message.contains("code: empty token"));
    auto query = refql::select<item>().order_by(refql::field<^^item::key>.ascending());
    int seen = 0;
    auto status = refql::for_each_view(db, query, [&](const refql::view_t<item>& row) {
        static_assert(std::same_as<decltype(row.code), token>);
        CHECK(refql::own(row).code.text == "abc");
        ++seen;
    });
    CHECK(!status && status.error().message.contains("code: empty token") && seen == 1);
    refql::postgres::parameter_list writer;
    CHECK(!refql::postgres::bind_record(writer, item{3, {std::string("a\0b", 3)}}));
    CHECK(writer.size() == 0);

    auto batch = require(refql::prepare_insert_many<item>(db, 2));
    item data[] = {{3, {"ok"}}, {4, {std::string("a\0b", 3)}}};
    auto failed = batch.execute(data);
    CHECK(!failed && failed.error().message.contains("code"));
    auto counted = refql::insert_many(db, data, refql::without_keys);
    CHECK(!counted && counted.error().message.contains("code"));
    CHECK(!require(refql::find<item>(db, 3)));
    data[1].code.text = "valid";
    CHECK(require(batch.execute(data)) == std::vector<int>({3, 4}));

    require(refql::create_table<custom_key>(db));
    custom_key keys[] = {{{"b"}}, {{"a"}}};
    auto result = require(refql::insert_many(db, keys));
    CHECK(result.size() == 2 && result[0].text == "b" && result[1].text == "a");
    keys[0].key.text.clear();
    require(db.execute("SAVEPOINT before_decode"));
    auto invalid_key = refql::insert_many(db, std::span(keys).first(1));
    CHECK(!invalid_key && invalid_key.error().message.contains("empty token"));
    // The failed decode happened after a successful insert. Undo it before reusing the key.
    require(db.execute("ROLLBACK TO before_decode"));
    keys[1].key.text = "c";
    CHECK(require(refql::insert_many(db, keys, refql::without_keys | refql::batch_size{2})) == 2);
}
