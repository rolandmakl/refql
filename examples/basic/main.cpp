#include <refql/crud.hpp>
#include <refql/sqlite.hpp>

#include <cstdint>
#include <iostream>
#include <string>

struct note
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id{};
    std::string text;
};

template<class DB>
refql::result<void> edit_notes(DB& db)
{
    auto created = refql::create_table<note>(db);
    if (!created)
        return created;

    auto id = refql::insert(db, note{.text = "first draft"});
    if (!id)
        return refql::unexpected(id.error());

    auto found = refql::find<note>(db, *id);
    if (!found)
        return refql::unexpected(found.error());
    if (!*found)
        return refql::unexpected(refql::error{1, 1, "missing note", "find"});

    auto& saved = **found;
    saved.text = "final draft";
    auto updated = refql::update(db, saved);
    if (!updated)
        return refql::unexpected(updated.error());

    auto notes = refql::list<note>(db);
    if (!notes)
        return refql::unexpected(notes.error());
    for (const auto& item : *notes)
        std::cout << item.id << "  " << item.text << '\n';

    auto erased = refql::erase<note>(db, saved.id);
    if (!erased)
        return refql::unexpected(erased.error());
    if (*updated != 1 || *erased != 1)
        return refql::unexpected(refql::error{1, 1, "unexpected row count", "edit_notes"});
    return {};
}

int main()
{
    auto db = refql::sqlite::connection::open(":memory:");
    auto result = db.and_then([](auto& connection) { return edit_notes(connection); });
    if (!result)
        std::cerr << result.error().operation << " failed, " << result.error().message << '\n';
    return result ? 0 : 1;
}
