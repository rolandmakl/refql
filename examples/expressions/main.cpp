#include "../catalog.hpp"

using namespace demo;

// The column can be a reflected token or a checked runtime choice.
auto search(auto query, auto column, std::string_view suffix)
{
    auto text = refql::trim(column);
    auto label = refql::concat(refql::upper(text), suffix);
    auto shelf_number = refql::coalesce(shelf_id, 0);
    return query.where(refql::length(text) >= std::int64_t{6})
        .order_by(refql::lower(text).ascending()).project(label, shelf_number);
}

int main()
{
    return run([](auto& db) {
        populate(db);
        auto typed = search(refql::select<book>(), title, "!");
        auto expected = require(refql::execute(db, typed));

        auto query = refql::dynamic_select<book>();
        auto column = require(query.resolve_as<std::string>("title"));
        auto plan = require(refql::prepare_select(db, search(query, column, "?")));
        auto rows = require(plan.execute(search(query, column, "!")));
        check(rows == expected && rows.size() == 4);
        for (const auto& [label, number] : rows)
            std::cout << label << " on shelf " << number << '\n';

        auto edit = refql::update<book>().set(title, refql::concat(title, " (new)"))
            .where(id == 4).returning(refql::upper(title));
        auto labels = require(refql::execute(db, edit));
        check(labels == std::vector<std::string>{"ESSAYS (NEW)"});
    });
}
