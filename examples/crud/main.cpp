#include "../common.hpp"
#include <refql/crud.hpp>

struct [[=refql::table{"demo_notes"}]] note
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id{};
    std::string text;
};

int main()
{
    using demo::require;
    return demo::run([](auto& db) {
        require(refql::create_table<note>(db));
        demo::check(require(refql::validate_table<note>(db)).valid());
        auto key = require(refql::insert(db, note{.text = "Draft"}));
        auto saved = require(refql::find<note>(db, key)).value();
        saved.text = "Final";
        demo::check(require(refql::update(db, saved)) == 1);
        auto notes = require(refql::list<note>(db));
        demo::check(notes.size() == 1 && notes[0].text == "Final");
        std::cout << key << ' ' << notes[0].text << '\n';
        demo::check(require(refql::erase<note>(db, key)) == 1);
        demo::check(!require(refql::find<note>(db, key)));

        auto add = require(refql::prepare_insert<note>(db));
        auto first = require(add.execute(note{.text = "One"}));
        auto second = require(add.execute(note{.text = "Two"}));
        demo::check(first != second && require(refql::list<note>(db)).size() == 2);
    });
}
