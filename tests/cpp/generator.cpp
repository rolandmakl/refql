#include <generator>
#include <iostream>
#include <ranges>

static_assert(__cpp_impl_coroutine >= 201902L);
static_assert(__cpp_lib_generator >= 202207L);

std::generator<int> sequence(int& reads)
{
    for (int i = 1; i <= 3; ++i) {
        ++reads;
        co_yield i;
    }
}

int main()
{
    std::cout << "__cpp_impl_coroutine=" << __cpp_impl_coroutine << '\n'
              << "__cpp_lib_generator=" << __cpp_lib_generator << '\n';
    int reads = 0;
    auto values = sequence(reads);
    static_assert(std::ranges::input_range<decltype(values)>);
    static_assert(!std::ranges::forward_range<decltype(values)>);
    if (reads != 0)
        return 1;
    for (int value : values) {
        if (value != reads)
            return 1;
        if (value == 2)
            break;
    }
    return reads == 2 ? 0 : 1;
}
