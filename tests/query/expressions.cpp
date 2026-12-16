#include <refql/query.hpp>

struct person
{
    [[=refql::transient{}]] std::string cache;
    std::optional<int> age;
    std::string name;
    bool active;
    static int shared;
};

struct other { int id; };

using refql::field;
using enum refql::expression_op;
constexpr auto age = field<^^person::age>;
constexpr auto name = field<^^person::name>;
constexpr auto active = field<^^person::active>;
constexpr auto id = field<^^other::id>;

template<std::meta::info Member>
concept queryable = requires { refql::field<Member>; };

template<class F, class V>
concept comparable = requires(F f, V v) { f == v; f >= v; };

template<class F>
concept nullable = requires(F f) { f.is_null(); f.is_not_null(); f == std::nullopt; };

template<class F>
concept person_filter = requires(F f) { refql::select<person>().where(f); };

template<class F>
concept person_sort = requires(F f) { refql::select<person>().order_by(f.descending()); };

template<class F, class G>
concept combinable = requires(F f, G g) { f && g; f || g; };

template<class V>
concept page_size = requires(V v) { refql::select<person>().limit(v).offset(v); };

static_assert(queryable<^^person::age> && !queryable<^^person::cache>);
static_assert(!queryable<^^person::shared> && !queryable<^^person>);
static_assert(comparable<decltype(age), int> && comparable<decltype(name), std::string_view>);
static_assert(!comparable<decltype(age), double> && !comparable<decltype(age), std::string>);
static_assert(!comparable<decltype(name), int> && !comparable<decltype(active), int>);
static_assert(!comparable<decltype(age), std::optional<int>>);
static_assert(nullable<decltype(age)> && !nullable<decltype(name)>);
static_assert(person_filter<decltype(age > 5)> && !person_filter<decltype(id > 5)>);
static_assert(!person_filter<bool> && !person_filter<decltype(age)>);
static_assert(person_sort<decltype(age)> && !person_sort<decltype(id)>);
static_assert(combinable<decltype(age == 5), decltype(id == 5)>);
static_assert(!person_filter<decltype((age == 5) && (id == 5))>);
static_assert(page_size<unsigned> && !page_size<double> && !page_size<bool>);

int main()
{
    auto base = refql::select<person>();
    static_assert(base.description.predicate.empty() && base.description.ordering.empty());
    auto q = base.where(age >= 18 && (name != "Bob" || age == std::nullopt))
                 .where(!(active == false))
                 .order_by(name.descending()).order_by(age.ascending()).limit(10);
    constexpr auto shape = decltype(q)::description;
    constexpr auto nodes = shape.predicate;
    static_assert(nodes.size() == 8);
    static_assert(nodes[0].column.field_index == 0 && nodes[0].operand_index == 1);
    static_assert(nodes[1].column.field_index == 1 && nodes[1].operand_index == 2);
    static_assert(nodes[2].operation == is_null && nodes[2].operand_index == 0);
    static_assert(nodes[3].operation == logical_or && nodes[4].operation == logical_and);
    static_assert(nodes[5].column.field_index == 2 && nodes[5].operand_index == 3);
    static_assert(nodes[6].operation == logical_not && nodes[7].operation == logical_and);
    static_assert(shape.ordering.size() == 2 && shape.ordering[0].column.field_index == 1);
    static_assert(shape.ordering[1].direction == refql::sort_direction::ascending);
    static_assert(shape.has_limit && !shape.has_offset);
}
