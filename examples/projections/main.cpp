#include "../catalog.hpp"

using namespace demo;

struct card
{
    std::string title;
    int id;
};

int main()
{
    return run([](auto& db) {
        populate(db);
        auto books = refql::select<book>().order_by(id.ascending());
        auto cards = require(refql::execute(db, books.project<card>()));
        auto runtime = require(books.project(require(books.resolve("title")), require(books.resolve("id"))));
        auto rows = require(refql::execute(db, runtime));
        check(cards.size() == 4 && rows.size() == cards.size());
        for (std::size_t i = 0; i < cards.size(); ++i) {
            check(require(rows[i].get(title)) == cards[i].title);
            std::cout << cards[i].id << ' ' << cards[i].title << '\n';
        }
    });
}
