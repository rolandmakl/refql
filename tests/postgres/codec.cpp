#include "check.hpp"

using namespace refql::postgres;
using test::require;
using namespace std::chrono;

int main()
{
    auto db = test::open();
    auto roundtrip = [&]<class T>(T value) {
        parameter_list params;
        require(bind_value(params, 1, value));
        auto data = require(db.execute("SELECT $1", params));
        params.clear();
        CHECK(require(read_value<T>(require(data.row(0)), 0)) == value);
    };
    roundtrip(std::int8_t{-127});
    roundtrip(std::uint16_t{65535});
    roundtrip(std::uint32_t{4294967295});
    roundtrip(std::numeric_limits<std::int64_t>::min());
    roundtrip(false);
    roundtrip(true);
    roundtrip(1.25f);
    roundtrip(0.125);
    roundtrip(std::string("árvíz"));
    roundtrip(std::string{});
    roundtrip(std::vector{std::byte{0},std::byte{255}});
    roundtrip(std::vector<std::byte>{});
    roundtrip(std::optional<int>{});
    roundtrip(std::optional<std::string>{"text"});
    roundtrip(sys_seconds{seconds{-12}});
    auto raw = require(db.execute("SELECT 256::smallint, 'infinity'::float8, NULL::text, "
                                  "'2000-01-01 00:00:00.01+00'::timestamptz, to_timestamp(0)"));
    auto row = require(raw.row(0));
    CHECK(!read_value<std::uint8_t>(row,0) && !read_value<double>(row,1));
    CHECK(!read_value<std::optional<int>>(row,2) && !read_value<std::string>(row,2));
    CHECK(!read_value<sys_seconds>(row,3) && require(read_value<sys_seconds>(row,4)) == sys_seconds{});
    parameter_list params;
    CHECK(!bind_value(params,1,std::string("a\0b",3)));
    CHECK(!bind_value(params,1,std::numeric_limits<std::uint64_t>::max()));
    CHECK(!bind_value(params,1,sys_seconds::max()));
    CHECK(!bind_value(params,1,std::numeric_limits<float>::quiet_NaN()));
    CHECK(params.size() == 0);
}
