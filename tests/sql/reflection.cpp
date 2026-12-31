#include <refql/reflection/expression.hpp>
#include <refql/sql/ast/detail/parser.hpp>

#include <cstdlib>

namespace ast = refql::sql::ast;

struct [[=refql::table{"stock"}]] product
{
    int qty;
    [[=refql::column{"unit\"price"}]] int price;
    std::optional<int> discount;
    std::string name;
};

constexpr auto qty = refql::field<^^product::qty>;
constexpr auto price = refql::field<^^product::price>;
constexpr auto discount = refql::field<^^product::discount>;
constexpr auto label = refql::field<^^product::name>;

constexpr auto total = refql::describe_expression<product, [] { return qty * price - 5; }>();
static_assert(total.size() == 5);
static_assert(total.source() == R"((("qty" * "unit""price") - 5))");

// Form field tokens while the owner is incomplete and resolve their
// persisted indices only after reflection can see the entire record.
struct formula
{
    std::meta::info expression;
    consteval formula(auto e) : expression(std::meta::reflect_constant(e)) {}
};

struct line
{
    int qty;
    int price;
    [[=formula{refql::field<^^line::qty> * refql::field<^^line::price>}]] int amount;
};
constexpr auto annotation = refql::detail::annotation<formula>(^^line::amount).value();
constexpr auto amount = refql::describe_expression<line, [] { return [:annotation.expression:]; }>();
static_assert(amount.source() == R"(("qty" * "price"))");

struct mock {};
refql::result<std::vector<ast::schema_expression>> execute_inspect_expressions(
    mock&, std::string_view table, ast::parse_options)
{
    if (table != "stock") std::abort();
    return {};
}

int main()
{
    mock db;
    if (!refql::inspect_expressions<product>(db)) return 1;
    auto check = [](const auto& expression) {
        auto tree = refql::make_expression_tree<product>(expression);
        for (auto input : {std::string(tree.source()), ast::format(tree)}) {
            auto parsed = ast::detail::parse(input, {}, {});
            if (!parsed || !(tree == *parsed)) std::abort();
        }
    };
    check(qty * price - refql::coalesce(discount, 0));
    check(refql::case_when(qty > 1 && discount.is_not_null(), price).otherwise(-2));
    check(refql::concat(refql::lower(label), "'s ", refql::trim(label)));
    check(refql::abs(qty - price) < 3);
    check(-qty * -5);
    check(refql::cast<double>(price) * 1.5);
    check(refql::nullif(qty, 2).is_null());
    check(refql::replace(label, "a", "b"));
    check(refql::substring(label, 1, 2));
    try {
        check(refql::concat(label, std::string("a\0b", 3)));
        return 2;
    } catch (const std::invalid_argument&) {}
}
