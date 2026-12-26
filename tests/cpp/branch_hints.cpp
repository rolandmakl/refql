#include <refql/refql.hpp>

#include <string_view>

#define STRINGIFY_IMPL(x) #x
#define STRINGIFY(x) STRINGIFY_IMPL(x)

constexpr std::string_view likely_hint = STRINGIFY(REFQL_LIKELY);
constexpr std::string_view unlikely_hint = STRINGIFY(REFQL_UNLIKELY);

#if __cplusplus >= 202002L && (defined(__GNUC__) || defined(__clang__)) && defined(__has_cpp_attribute)
#  if __has_cpp_attribute(likely)
static_assert(likely_hint == "[[likely]]");
#  else
static_assert(likely_hint.empty());
#  endif
#  if __has_cpp_attribute(unlikely)
static_assert(unlikely_hint == "[[unlikely]]");
#  else
static_assert(unlikely_hint.empty());
#  endif
#else
static_assert(likely_hint.empty() && unlikely_hint.empty());
#endif

constexpr int choose(bool condition)
{
    if (condition) REFQL_LIKELY
        return 1;
    else REFQL_UNLIKELY
        return 2;
}

static_assert(choose(true) == 1 && choose(false) == 2);

int main() {}
