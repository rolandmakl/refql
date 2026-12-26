#include "../../src/sql/find.hpp"
#include "../../src/sql/mutation.hpp"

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
    auto find = sql::bulk_find(table, "public.", 2, '$', "INTEGER");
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

    const std::size_t assignments[]{1};
    const expression_node predicate[] = {{expression_op::in, {0, 0}, 1, 3}};
    mutation_description edit{table, crud_operation::update, assignments, predicate, false};
    auto update = refql::sql::mutation_sql(edit, "main.", '?', 4, -1, -2);
    if (!update || *update != R"(UPDATE main."items" AS t SET "x""y" = ?1 WHERE t."id" IN (?2, ?3, ?4))")
        return 3;
    return refql::sql::mutation_sql(edit, "main.", '?', 3, -1, -2).has_value();
}
