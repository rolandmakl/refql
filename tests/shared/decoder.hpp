#ifndef REFQL_TEST_DECODER_H
#define REFQL_TEST_DECODER_H

#include <refql/record_decoder.hpp>

namespace contract {

struct numbers
{
    int first;
    std::optional<int> second;
};

void check_decoding(auto run)
{
    refql::record_decoder<numbers> decoder;
    auto verify = [&](const auto& row, int first, std::optional<int> second) {
        auto result = test::require(decoder.decode(row));
        CHECK(result.first == first && result.second == second);
    };
    auto expired = run("SELECT 1 AS first, 2 AS second UNION ALL SELECT 3, NULL",
                       [&](auto next) {
                           verify(next(), 1, 2);
                           auto last = next();
                           verify(last, 3, {});
                           return last;
                       });
    CHECK(!decoder.decode(expired));
    run("SELECT 5 AS second, 4 AS first UNION ALL SELECT 7, 6", [&](auto next) {
        verify(next(), 4, 5);
        run("SELECT 17 AS first, 18 AS second", [&](auto other) { verify(other(), 17, 18); });
        verify(next(), 6, 7);
    });
    run("SELECT 1 AS first, 2 AS first", [&](auto next) { CHECK(!decoder.decode(next())); });
    run("SELECT 8 AS first, 9 AS second UNION ALL SELECT NULL, 11 UNION ALL SELECT 12, 13",
        [&](auto next) {
            verify(next(), 8, 9);
            auto failure = decoder.decode(next());
            CHECK(!failure && failure.error().message.contains("first"));
            verify(next(), 12, 13);
        });
}

} // namespace contract

#endif // REFQL_TEST_DECODER_H
