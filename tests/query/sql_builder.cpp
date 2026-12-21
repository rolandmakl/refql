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

    const std::size_t assignments[]{1};
    const expression_node predicate[] = {{expression_op::in, {0, 0}, 1, 3}};
    mutation_description edit{table, crud_operation::update, assignments, predicate, false};
    auto update = refql::sql::mutation_sql(edit, "main.", '?', 4, -1, -2);
    if (!update || *update != R"(UPDATE main."items" AS t SET "x""y" = ?1 WHERE t."id" IN (?2, ?3, ?4))")
        return 3;
    return refql::sql::mutation_sql(edit, "main.", '?', 3, -1, -2).has_value();
}
