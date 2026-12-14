#include <meta>

struct tag {
    int value;
};

struct record {
    [[=tag{42}]] int id;
};

static_assert([] consteval {
    const auto annotations = std::meta::annotations_of(^^record::id);
    return annotations.size() == 1
        && std::meta::extract<tag>(annotations.front()).value == 42;
}());

int main() {}
