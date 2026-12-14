#include <expected>
#include <iostream>

int main()
{
    std::cout << "__cpp_lib_expected=" << __cpp_lib_expected << '\n';
    using result = std::expected<int, int>;
    auto increment = [](int n) -> result { return n + 1; };
    static_assert(result{1}.and_then(increment) == 2);
    static_assert(result{std::unexpected{7}}.and_then(increment) == std::unexpected{7});
}
