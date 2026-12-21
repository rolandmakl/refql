#include "check.hpp"
#include "../shared/views.hpp"

int main()
{
    auto db = test::open();
    view_tests::run(db);
    {
        auto buffer = test::require(db.execute("SELECT 'hello'::text, decode('00FF','hex')"));
        auto row = test::require(buffer.row(0));
        auto text = test::require(read_view_value<std::string>(row, 0));
        auto blob = test::require(read_view_value<view_tests::bytes>(row, 1));
        CHECK(text == "hello" && text.data() == test::require(row.value(0, 25)).data());
        CHECK(blob.size() == 2 && blob.data() == std::as_bytes(std::span(test::require(row.value(1, 17)))).data());
        CHECK(!read_view_value<view_tests::bytes>(row, 0));
        CHECK(!read_view_value<std::string>(row, 1));
    }
    auto tx = test::require(db.begin_transaction());
    test::require(db.execute("CREATE TABLE public.broken_view(name INTEGER)"));
    test::require(db.execute("INSERT INTO public.broken_view SELECT generate_series(1,10000)"));
    view_tests::invalid(db);
    test::require(db.execute("DROP TABLE public.broken_view"));
    test::require(db.execute("CREATE TABLE public.broken_view(name TEXT)"));
    test::require(db.execute("INSERT INTO public.broken_view VALUES (NULL)"));
    view_tests::invalid(db);
}
