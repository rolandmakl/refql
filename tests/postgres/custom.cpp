#include "check.hpp"
#include <refql/crud.hpp>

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
    refql::postgres::parameter_list writer;
    CHECK(!refql::postgres::bind_record(writer, item{3, {std::string("a\0b", 3)}}));
    CHECK(writer.size() == 0);
}
