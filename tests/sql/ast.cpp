#include <refql/sql/ast.hpp>
#include <refql/sql/ast/detail/parser.hpp>
#ifdef TEST_SQLITE
#include <refql/sqlite/parser.hpp>
#endif
#ifdef TEST_POSTGRES
#include <refql/postgres/parser.hpp>
#endif

#include <cstdlib>
#include <iostream>
#include <random>

namespace {

namespace ast = refql::sql::ast;
using op = ast::binary_operator;
using error = ast::parse_error_kind;

#define CHECK(...) do { if (!(__VA_ARGS__)) { \
    std::cerr << __FILE__ << ':' << __LINE__ << " failed " << #__VA_ARGS__ << '\n'; \
    std::abort(); } } while (false)

constexpr auto parse(std::string_view input, ast::parse_options options = {})
{
#if defined(TEST_SQLITE)
    return refql::sqlite::parse_expression(input, options);
#elif defined(TEST_POSTGRES)
    return refql::postgres::parse_expression(input, options);
#else
    return ast::detail::parse(input, {}, options);
#endif
}

template<class T>
constexpr const T& get(ast::tree_view tree, ast::id index)
{
    return std::get<T>(tree.node(index).value);
}

template<class T>
constexpr const T& root(ast::tree_view tree)
{
    return get<T>(tree, tree.root());
}

constexpr bool product(ast::tree_view t)
{
    if (t.size() != 5 || t.root().value != 4) return false;
    auto mul = root<ast::binary>(t);
    auto sub = get<ast::binary>(t, mul.right);
    return mul.operation == op::multiply && sub.operation == op::subtract
        && t.text(get<ast::column>(t, mul.left).name) == "quantity"
        && t.text(get<ast::column>(t, sub.right).name) == "discount"
        && t.source(t.node(mul.right).source) == "price - discount";
}

constexpr bool traversal(ast::tree_view t)
{
    std::vector<unsigned> order;
    ast::visit_preorder(t, [&](ast::id i, const ast::node&) { order.push_back(i.value); });
    if (order != std::vector<unsigned>{4, 0, 3, 1, 2}) return false;
    order.clear();
    ast::visit_postorder(t, [&](ast::id i, const ast::node&) { order.push_back(i.value); });
    return order == std::vector<unsigned>{0, 1, 2, 3, 4}
        && ast::visit(t, t.root(), [](const auto& n) { return std::same_as<decltype(n), const ast::binary&>; });
}

constexpr auto formula = [] { return parse("quantity * (price - discount)"); };
inline constexpr auto fixed = ast::make_static_tree<formula>();
static_assert(product(fixed) && traversal(fixed));
static_assert([] { auto t = formula(); return t && product(*t); }());
static_assert(std::is_nothrow_move_constructible_v<ast::tree>);
static_assert(std::is_nothrow_move_assignable_v<ast::tree>);
static_assert(!std::is_convertible_v<ast::tree&&, ast::tree_view>);
static_assert(parse("a + (").error().kind == error::missing_operand);

inline constexpr auto choice = ast::make_static_tree<[] {
    return parse("CASE x WHEN 1 THEN round(f(a,b),2) WHEN 2 THEN 0 ELSE CURRENT_TIMESTAMP END");
}>();
static_assert(choice.size() == 11);
static_assert(choice.children(root<ast::case_>(choice).branches).size() == 4);
static_assert(get<ast::special>(choice, *root<ast::case_>(choice).fallback).kind ==
              ast::special_value_kind::current_timestamp);

void storage()
{
    ast::tree empty;
    CHECK(empty.empty() && empty.root() == ast::id{});
    ast::visit_preorder(empty, [](auto, auto&) { std::abort(); });
    ast::tree copy;
    {
        std::string source(fixed.source());
        auto result = parse(source);
        source.clear();
        CHECK(result && product(*result));
        copy = *result;
        CHECK(copy.source().data() != result->source().data());
    }
    auto moved = std::move(copy);
    CHECK(product(moved) && traversal(moved));
    try {
        (void)moved.node(ast::id{5});
        CHECK(false);
    } catch (const std::out_of_range&) {}
    try {
        (void)moved.children({1, 500});
        CHECK(false);
    } catch (const std::out_of_range&) {}

    std::vector<unsigned> seen;
    ast::visit_preorder(choice, [&](ast::id i, auto&) { seen.push_back(i.value); });
    CHECK(seen == std::vector<unsigned>{10, 0, 1, 6, 4, 2, 3, 5, 7, 8, 9});
    auto branches = choice.children(root<ast::case_>(choice).branches);
    auto args = choice.children(get<ast::function>(choice, branches[1]).arguments);
    CHECK(args.size() == 2 && args[0].value == 4 && args[1].value == 5);
}

void arithmetic()
{
    auto t = parse("-a + b * c / d % e - +f");
    CHECK(t);
    auto sub = root<ast::binary>(*t);
    auto add = get<ast::binary>(*t, sub.left);
    auto mod = get<ast::binary>(*t, add.right);
    auto div = get<ast::binary>(*t, mod.left);
    CHECK(sub.operation == op::subtract && add.operation == op::add);
    CHECK(mod.operation == op::modulo && div.operation == op::divide);
    CHECK(get<ast::binary>(*t, div.left).operation == op::multiply);
    CHECK(get<ast::unary>(*t, add.left).operation == ast::unary_operator::negative);
    CHECK(get<ast::unary>(*t, sub.right).operation == ast::unary_operator::positive);
    auto bitwise = parse("~x");
    CHECK(bitwise && root<ast::unary>(*bitwise).operation == ast::unary_operator::bitwise_not);
    CHECK(parse("(a < b) = c"));
}

void backend_rules()
{
#ifdef TEST_SQLITE
    {
        using refql::sqlite::parse_expression;
        auto concat = parse_expression("a + b || c");
        CHECK(concat && root<ast::binary>(*concat).operation == op::add);
        auto comparison = parse_expression("a < b = c");
        CHECK(comparison && root<ast::binary>(*comparison).operation == op::equal);
        CHECK(parse_expression("a == 0") && parse_expression("x IN ()"));
        CHECK(parse_expression("[column]") && !parse_expression("x::int"));
        auto blob = parse_expression("X'00Ff'");
        CHECK(blob && root<ast::literal>(*blob).kind == ast::literal_kind::blob);
        auto bad = parse_expression("X'123'");
        CHECK(!bad && bad.error().kind == error::invalid_blob);
    }
#endif
#ifdef TEST_POSTGRES
    {
        using refql::postgres::parse_expression;
        auto concat = parse_expression("a + b || c");
        CHECK(concat && root<ast::binary>(*concat).operation == op::concat);
        CHECK(!parse_expression("a < b = c") && !parse_expression("a == 0"));
        CHECK(!parse_expression("x IN ()"));
        CHECK(parse_expression("/* nested /* block */ comment */ CAST(a AS DOUBLE PRECISION)"));
        auto converted = parse_expression("cast(x AS numeric(12, 4))::bigint");
        CHECK(converted);
        auto outer = root<ast::cast>(*converted);
        CHECK(converted->text(outer.type) == "bigint");
        CHECK(converted->text(get<ast::cast>(*converted, outer.operand).type) == "numeric(12, 4)");
    }
#endif
}

void predicates()
{
    auto t = parse("NOT a + 1 BETWEEN b AND c AND d NOT IN (3, 4, NULL) OR v IS NOT NULL", {});
    CHECK(t);
    auto either = root<ast::binary>(*t);
    auto both = get<ast::binary>(*t, either.left);
    CHECK(either.operation == op::logical_or && both.operation == op::logical_and);
    CHECK(get<ast::null_test>(*t, either.right).negated);
    auto neg = get<ast::unary>(*t, both.left);
    CHECK(neg.operation == ast::unary_operator::logical_not);
    auto range = get<ast::between>(*t, neg.operand);
    CHECK(!range.negated && get<ast::binary>(*t, range.operand).operation == op::add);
    auto list = get<ast::in>(*t, both.right);
    CHECK(list.negated && t->children(list.values).size() == 3);
    auto outside = parse("a NOT BETWEEN 1 AND 3", {});
    auto is_null = parse("a IS NULL", {});
    CHECK(outside && root<ast::between>(*outside).negated);
    CHECK(is_null && !root<ast::null_test>(*is_null).negated);
    for (auto comparison : {"a < b", "a <= b", "a > b", "a >= b", "a = b", "a != b", "a <> b"})
        CHECK(parse(comparison, {}));
}

void literals()
{
    auto t = parse(R"( /* a */ coalesce('it''s,)', "a""b", col, 123, .5e+02, TRUE, null) -- ok)");
    CHECK(t);
    auto f = root<ast::function>(*t);
    auto args = t->children(f.arguments);
    CHECK(t->text(f.name) == "coalesce" && args.size() == 7);
    CHECK(t->text(get<ast::literal>(*t, args[0]).value) == "'it''s,)'");
    CHECK(t->text(get<ast::column>(*t, args[1]).name) == R"("a""b")");
    CHECK(get<ast::literal>(*t, args[3]).kind == ast::literal_kind::integer);
    CHECK(get<ast::literal>(*t, args[4]).kind == ast::literal_kind::real);
    CHECK(get<ast::literal>(*t, args[5]).kind == ast::literal_kind::boolean);
    CHECK(get<ast::literal>(*t, args[6]).kind == ast::literal_kind::null);
    CHECK(parse("random()") && parse("CURRENT_DATE") && parse("current_time"));
    auto conditional = parse("cAsE WHEN a >= 2 THEN CASE b WHEN 1 THEN 0 END ELSE -1 END");
    CHECK(conditional && !root<ast::case_>(*conditional).operand);
}

void comparison()
{
    static_assert([] {
        auto a = parse("f((x), 1)");
        auto b = parse("f(/*comment*/ x, 1)");
        return a && b && *a == *b;
    }());
    auto a = parse("f((x + 1), 2)");
    auto b = parse("f((x + 3), 4)");
    CHECK(a && b && *a != *b);
    auto report = ast::compare(*a, *b);
    CHECK(report.different() && report.differences.size() == 2);
    const auto& first = report.differences[0];
    CHECK(first.kind == ast::difference_kind::literal_value_mismatch);
    CHECK(first.path == std::vector<std::uint32_t>{0, 1});
    CHECK(first.expected == "1" && first.actual == "3");
    CHECK(a->source(*first.expected_source) == "1");
    CHECK(b->source(*first.actual_source) == "3");
    CHECK(ast::format(report).find("root[0][1]") != std::string::npos);
    CHECK(ast::compare(ast::tree_view{}, *b).different());
}

void randomized()
{
    std::mt19937 random(27);
    auto generate = [&](auto& self, int depth) -> std::string {
        if (!depth || random() % 5 == 0) return random() % 2 ? "price" : std::to_string(random() % 100);
        auto left = self(self, depth - 1);
        switch (random() % 4) {
        case 0: return "(- " + left + ")";
        case 1: return "abs(" + left + ")";
        case 2: return "COALESCE(" + left + ", " + self(self, depth - 1) + ")";
        default: return "(" + left + " " + "+-*/%"[random() % 5] + " " + self(self, depth - 1) + ")";
        }
    };
    for (int i = 0; i < 500; ++i) {
        auto sql = generate(generate, 6);
        auto tree = parse(sql);
        CHECK(tree);
        auto printed = parse(ast::format(*tree));
        CHECK(printed && *tree == *printed);
        sql.resize(random() % sql.size());
        for (int j = 0; j < i % 16; ++j) sql += static_cast<char>(random() % 128);
        auto result = parse(sql);
        if (!result) {
            auto where = result.error().source;
            CHECK(where.offset <= sql.size() && where.length <= sql.size() - where.offset);
            CHECK(!ast::format(result.error()).empty());
        } else {
            auto again = parse(ast::format(*result));
            CHECK(again && *result == *again);
        }
    }
}

void failures()
{
    auto bad = [](std::string_view input, error kind, ast::parse_options options = {}) {
        auto result = parse(input, options);
        CHECK(!result && result.error().kind == kind && !result.error().message.empty());
        auto range = result.error().source;
        CHECK(range.offset <= input.size() && range.length <= input.size() - range.offset);
    };
    bad("", error::unexpected_end);
    bad(std::string(20000, '('), error::nesting_limit_exceeded, {{.max_depth = 50000}});
    bad("a + )", error::missing_operand);
    bad("a + (b", error::missing_parenthesis);
    bad("a + b c", error::trailing_input);
    bad("a * (SELECT x)", error::unsupported_syntax);
    bad("a; SELECT 1", error::unsupported_syntax);
    bad("x + ?", error::unsupported_syntax);
    bad("/*", error::unterminated_comment);
    bad("'abc", error::unterminated_string);
    bad("\"abc", error::unterminated_identifier);
    bad("1e-", error::invalid_number);
    bad("1.2.3", error::invalid_number);
    bad(std::string_view("x\0y", 3), error::unexpected_character);
    bad("abcdef", error::input_limit_exceeded, {{.max_input_bytes = 5}});
    bad("a+b", error::token_limit_exceeded, {{.max_tokens = 2}});
    bad("a+b", error::node_limit_exceeded, {{.max_nodes = 2}});
    bad("((x))", error::nesting_limit_exceeded, {{.max_depth = 2}});
    bad("a+b+c", error::nesting_limit_exceeded, {{.max_depth = 2}});
    CHECK(parse("a+b", {{.max_tokens = 3, .max_nodes = 3, .max_depth = 2}}));
    for (auto input : {"a IN (1,)", "x BETWEEN 1", "x IS NOT", "case when a then end",
                       "CAST(a AS )", "F(,)", "CASE x WHEN y THEN z", "x NOT y", "(a, b)"})
        CHECK(!parse(input));
    auto error_result = parse(std::string("quantity * (unit_price - )"));
    CHECK(!error_result && error_result.error().source == ast::source_range{25, 1});
    CHECK(error_result.error().expected == "expression" && error_result.error().actual == ")");
}

} // namespace

int main()
{
    storage();
    arithmetic();
    backend_rules();
    predicates();
    literals();
    failures();
    comparison();
    randomized();
}
