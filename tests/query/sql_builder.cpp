#include "../../src/sql/find.hpp"
#include "../../src/sql/mutation.hpp"
#include "../../src/sql/relationship.hpp"

#include <limits>

int main()
{
    using namespace refql;
    sql::builder text(1);
    auto maximum = std::numeric_limits<std::size_t>::max();
    text.identifier("a\"\"b\"").append(" = ").parameter('$', maximum);
    if (std::move(text).finish() != R"("a""""b""" = $)" + std::to_string(maximum))
        return 1;

    column_metadata cols[2]{};
    cols[0].name = "id";
    cols[0].primary_key = true;
    cols[1].name = "x\"y";
    table_metadata table{"items", cols, 0};
    auto find = sql::bulk_find({table, crud_operation::find, 2}, "public.", '$', "INTEGER");
    if (find != R"(WITH wanted(pos, k) AS (VALUES (0, $1::INTEGER), (1, $2::INTEGER)) )"
               R"(SELECT t."id", t."x""y" FROM wanted LEFT JOIN public."items" AS t )"
               R"(ON t."id" = wanted.k ORDER BY wanted.pos)")
        return 2;

    const source_description source{table};
    sort_term order[] = {{{0, 1}, sort_direction::ascending}, {{0, 0}, sort_direction::ascending}};
    expression_node boundary{expression_op::after_order, {}, 1, 2};
    select_description query{{&boundary, 1}, order, true, false, {}, {&source, 1}};
    if (!sql::validate(query, 3, -1, -2) || sql::validate(query, 2, -1, -2))
        return 4;
    auto render = [&](char prefix) {
        sql::builder output(64);
        std::size_t slot = 0;
        sql::append_predicate(output, query.predicate, slot, prefix, [&](projection_term term) {
            sql::append_column(output, query.sources, term.column);
        }, order);
        return std::move(output).finish();
    };
    if (render('?') != R"((t."x""y", t."id") > (?1, ?2))")
        return 5;
    order[0].direction = sort_direction::descending;
    if (sql::validate(query, 3, -1, -2))
        return 6;
    order[1].direction = sort_direction::descending;
    if (!sql::validate(query, 3, -1, -2) || render('$') != R"((t."x""y", t."id") < ($1, $2))")
        return 7;
    cols[1].nullable = true;
    if (sql::validate(query, 3, -1, -2))
        return 8;
    cols[1].nullable = false;
    boundary.operand_count = 1;
    if (sql::validate(query, 3, -1, -2))
        return 9;

    const std::size_t positions[]{1, 0};
    const index_metadata index{positions};
    source_description indexed{table};
    indexed.table.composite_indexes = {&index, 1};
    query.sources = {&indexed, 1};
    boundary.operation = expression_op::after_ranges;
    boundary.nulls = 1;
    if (sql::validate(query, 2, -1, -2))
        return 10; // Required column cannot have a NULL cursor.
    cols[1].nullable = true;
    if (!sql::validate(query, 2, -1, -2) || detail::indexed_order(indexed.table, order, false))
        return 11; // Reverse scan, native NULLs first only.
    boundary.nulls = 4;
    if (sql::validate(query, 2, -1, -2))
        return 12;
    boundary.nulls = 0;
    if (sql::validate(query, 3, -1, -2))
        return 13; // Missing cursor operand.
    boundary.operand_count = 2;
    order[0].direction = sort_direction::ascending;
    if (sql::validate(query, 3, -1, -2))
        return 14; // Only part of the index was reversed.
    cols[1].nullable = false;

    using op = value_operation;
    constexpr auto domain = aggregate_input::u8;
    value_program nodes{{op::field, domain, {0, 1}}};
    const projection_term projection{.domain = domain};
    select_description numbers{};
    numbers.sources = {&source, 1};
    numbers.projection = {&projection, 1};
    value_description program;
    numbers.expressions = {&program, 1};
    auto size = [&](char prefix, std::size_t count) {
        while (nodes.size() < 2 * count + 1) {
            nodes.push_back({op::parameter, domain});
            nodes.push_back({op::add, domain});
        }
        sql::builder output(64);
        std::size_t slots = 0;
        sql::append_program(output, nodes, prefix, slots, [&](auto col) {
            sql::append_column(output, numbers.sources, col);
        }, [](const auto&) {});
        return slots == count ? std::move(output).finish().size() : 0;
    };
    for (char prefix : {'?', '$'}) {
        nodes.resize(1);
        auto small = size(prefix, 16);
        auto large = size(prefix, 128);
        if (!small || !large || large > small * 9)
            return 15;
    }
    program = nodes;
    if (!sql::validate(numbers, 128, -1, -2) || sql::validate(numbers, 127, -1, -2))
        return 16;
    nodes.push_back({op::add, domain});
    program = nodes;
    if (sql::validate(numbers, 128, -1, -2)) return 17;
    nodes.pop_back();
    program = nodes;
    nodes.front().column.field_index = 2;
    if (sql::validate(numbers, 128, -1, -2)) return 18;
    nodes.front().column.field_index = 1;
    nodes.front().domain = aggregate_input::real64;
    if (sql::validate(numbers, 128, -1, -2)) return 19;

    nodes = {{op::field, domain}, {op::parameter, domain}, {op::coalesce, domain, {}, 2}};
    program = nodes;
    if (!sql::validate(numbers, 1, -1, -2)) return 20;
    // In-range links in the wrong order would exchange bound operands.
    auto pair = numbers;
    projection_term outputs[]{projection, projection};
    value_description children[]{program, program};
    pair.projection = outputs;
    pair.expressions = children;
    if (sql::validate(pair, 2, -1, -2)) return 46;
    outputs[1].value_index = 1;
    if (!sql::validate(pair, 2, -1, -2)) return 47;
    std::swap(outputs[0], outputs[1]);
    if (sql::validate(pair, 2, -1, -2)) return 48;
    outputs[0].value_index = 2;
    if (sql::validate(pair, 2, -1, -2)) return 49;
    nodes.back().arguments = 3;
    if (sql::validate(numbers, 1, -1, -2)) return 21;
    nodes.back() = {op::conditional, domain, {}, 2};
    if (sql::validate(numbers, 1, -1, -2)) return 22;
    nodes.front() = {op::predicate, aggregate_input::boolean};
    nodes.relink();
    if (sql::validate(numbers, 1, -1, -2)) return 23;
    relationship_condition test;
    test.predicate = {{expression_op::equal, {0, 0}, 1, 1}};
    program = {nodes, {&test, 1}};
    if (!sql::validate(numbers, 2, -1, -2) || sql::validate(numbers, 1, -1, -2)) return 24;
    nodes.front() = {op::field, aggregate_input::boolean};
    if (sql::validate(numbers, 2, -1, -2)) return 25;

    // Reusing a computed key must count its parameters exactly once.
    column_ref key{std::dynamic_extent, 0};
    relationship_condition bucket;
    bucket.test = relationship_test::scalar;
    bucket.scalar = {{op::field, domain}, {op::parameter, domain}, {op::modulo, domain}};
    numbers.grouping = {&key, 1};
    numbers.key_expressions = {&bucket, 1};
    nodes = {{op::group_key, domain, key}};
    program = nodes;
    if (!sql::validate(numbers, 1, -1, -2) || sql::validate(numbers, 0, -1, -2)) return 26;
    nodes.front().column.field_index = 1;
    if (sql::validate(numbers, 1, -1, -2)) return 27;
    nodes.front().column = key;
    numbers.key_expressions = {};
    if (sql::validate(numbers, 1, -1, -2)) return 28;
    numbers.grouping = {};
    if (sql::validate(numbers, 1, -1, -2)) return 29;

    const std::size_t assignments[]{1};
    const expression_node predicate[] = {{expression_op::in, {0, 0}, 1, 3}};
    mutation_description edit{table, crud_operation::update, assignments, predicate, false};
    auto update = refql::sql::mutation_sql(edit, "main.", '?', 4, -1, -2);
    if (!update || *update != R"(UPDATE main."items" AS t SET "x""y" = ?1 WHERE t."id" IN (?2, ?3, ?4))")
        return 3;
    if (sql::mutation_sql(edit, "main.", '?', 3, -1, -2)) return 30;

    // One SET parameter, three WHERE parameters and one RETURNING parameter.
    const assignment_input input{.operation = assignment_kind::expression, .domain = domain};
    auto returned = bucket.expression();
    edit.inputs = {&input, 1};
    edit.assignment_expressions = {&bucket, 1};
    edit.returning = {&projection, 1};
    edit.returning_expressions = {&returned, 1};
    for (char prefix : {'?', '$'}) {
        if (!sql::mutation_sql(edit, "", prefix, 5, -1, -2)) return 31;
        auto limited = sql::mutation_sql(edit, "", prefix, 4, -1, -2);
        if (limited || limited.error().code != -2) return 32;
    }
    auto invalid_input = input;
    invalid_input.expression_index = 1;
    edit.inputs = {&invalid_input, 1};
    if (sql::mutation_sql(edit, "", '?', 5, -1, -2)) return 50;
    edit.inputs = {&input, 1};
    edit.returning_expressions = {};
    if (sql::mutation_sql(edit, "", '?', 5, -1, -2)) return 33;
    edit.returning_expressions = {&returned, 1};
    edit.assignment_expressions = {};
    if (sql::mutation_sql(edit, "", '?', 5, -1, -2)) return 34;

    // Returning a checked operand unchanged needs no second guard.
    // The divisor still needs a nonzero check on the chosen result.
    auto scalar_sql = [](value_program values) {
        sql::builder output(64);
        std::size_t slots = 0;
        sql::append_program(output, values, '?', slots,
            [&](column_ref) { output.append("x"); }, [](const auto&) {});
        return std::move(output).finish();
    };
    nodes = {{op::field, domain}, {op::parameter, domain}, {op::nullif, domain},
             {op::parameter, domain}, {op::coalesce, domain, {}, 2}};
    if (scalar_sql(nodes) != "COALESCE(NULLIF(refql_u8(x), refql_u8(?1)), refql_u8(?2))") return 35;
    nodes.insert(nodes.begin(), {op::field, domain});
    nodes.push_back({op::divide, domain});
    if (scalar_sql(nodes) != "refql_u8((refql_u8(x) / refql_divisor_u8(COALESCE("
                             "NULLIF(refql_u8(x), refql_u8(?1)), refql_u8(?2)))))") return 36;
    nodes = {{op::field, aggregate_input::boolean}, {op::field, domain}, {op::conditional, domain, {}, 2}};
    if (scalar_sql(nodes) != "(CASE WHEN refql_bool(x) THEN refql_u8(x) END)") return 37;
    nodes = {{op::group_key, domain, key}, {op::parameter, domain}, {op::coalesce, domain, {}, 2}};
    if (scalar_sql(nodes) != "refql_u8(COALESCE(x, refql_u8(?1)))") return 38;

    // INSERT binds two values before the conflict assignment and filter.
    const std::size_t supplied[]{0, 1};
    insert_description merge{table, supplied, 0};
    mutation_description action{table, crud_operation::update, assignments, predicate, false};
    merge.on_conflict = &action;
    auto render_merge = [&](char prefix, std::size_t capacity) {
        return sql::insert_sql(merge, "", prefix, capacity, [](select_description) -> result<std::string> {
            return std::string{};
        });
    };
    for (auto prefix : {'?', '$'}) {
        if (!render_merge(prefix, 6) || render_merge(prefix, 5)) return 39;
        assignment_input copy{assignment_kind::column, {1, 1}};
        action.inputs = {&copy, 1};
        if (!render_merge(prefix, 5) || render_merge(prefix, 4)) return 40;
        copy.column.source_index = 2;
        if (render_merge(prefix, 6)) return 41;
        action.inputs = {};
    }
    merge.ignore = true;
    if (render_merge('?', 6)) return 42;
    merge.ignore = false;
    merge.conflict = std::dynamic_extent;
    if (render_merge('?', 6)) return 43;

    // Low-level callers may supply a cyclic view. Reject it before
    // computing branch parameter totals or recursively rendering SQL.
    query_combination cycle{combination_kind::union_all, numbers, numbers};
    cycle.left.combination = &cycle;
    auto compound = sql::combination_sql(cycle.left, "", '?', 64,
        [](auto&, auto, auto, std::string_view, std::string_view) -> std::string_view { return {}; },
        [](auto&&...) {});
    if (compound) return 44;
    predicate_tree malformed{{expression_op::is_null, {0, 0}},
                             {expression_op::is_null, {0, 1}}, {expression_op::logical_or}};
    malformed.front().links.parent = 99;
    select_description broken{malformed, {}, false, false, {}, {&source, 1}};
    if (sql::validate(broken, 2, -1, -2)) return 45;
    malformed.back().operation = expression_op::logical_and;
    malformed.back().links.first = 100;
    const column_ref match{};
    auto relationship = sql::relationship_sql({broken, {&match, 1}, 1}, "", '?', 64,
        [](auto&, auto, auto, std::string_view, std::string_view) -> std::string_view { return {}; },
        [](auto&&...) {}, [](auto&&...) {});
    if (relationship) return 51;
    return 0;
}
