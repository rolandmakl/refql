#include "common/dataset.hpp"
#include "backend.hpp"
#include <refql/reflection/expression.hpp>
#ifdef DB_sqlite
#include <refql/sqlite/parser.hpp>
namespace driver = refql::sqlite;
#else
#include <refql/postgres/parser.hpp>
namespace driver = refql::postgres;
#endif

namespace bench {

struct ast_stock
{
    int qty;
    int price;
    std::optional<int> discount;
    int total;
};

template<class Work>
void measure(const char* name, Work work)
{
    benchmark::RegisterBenchmark(name, [work](benchmark::State& state) {
        for (auto _ : state) {
            auto result = work();
            benchmark::DoNotOptimize(result);
        }
    })->UseRealTime();
}

} // namespace bench

int main(int argc, char** argv) try
{
    using namespace bench;
    namespace ast = refql::sql::ast;
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv)) return 2;
    database storage("memory");
    auto& db = storage.db;
    auto tx = take(db.begin_transaction());
    constexpr std::string_view input = "qty * price - coalesce(discount, 0)";
    take(db.execute("CREATE TABLE ast_stock(qty INTEGER NOT NULL, price INTEGER NOT NULL, "
                    "discount INTEGER, total INTEGER GENERATED ALWAYS AS (" + std::string(input) + ") STORED)"));
    auto table = describe_table(db, std::type_identity<ast_stock>{});
    auto parse = [&] { return driver::parse_expression(input); };
    auto tree = parse().value();
    auto resolve = [&](ast::tree_view t) {
        return driver::resolve_expression(t, table, {ast::context::generated_column, "total"});
    };
    auto expected = resolve(tree).value();
    auto reflected = refql::make_expression_tree<ast_stock>(
        refql::field<^^ast_stock::qty> * refql::field<^^ast_stock::price>
        - refql::coalesce(refql::field<^^ast_stock::discount>, 0));
    auto inspect = [&] { return refql::inspect_expressions<ast_stock>(db); };
    auto rows = take(inspect());
    check(rows.size() == 1 && rows[0].expression);
    auto actual = resolve(*rows[0].expression).value();
    check(ast::equivalent(expected, actual));
    check(ast::equivalent(resolve(reflected).value(), actual));
    auto render = [&] { return driver::render_expression(expected); };
    auto printed = driver::parse_expression(take(render())).value();
    check(ast::equivalent(expected, resolve(printed).value()));

    measure("ast/parse", parse);
    measure("ast/resolve", [&] { return resolve(tree); });
    measure("ast/compare", [&] { return ast::compare(expected, actual); });
    measure("ast/render", render);
    measure("ast/inspect", inspect);
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
    take(tx.rollback());
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
