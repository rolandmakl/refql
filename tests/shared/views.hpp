#ifndef REFQL_TEST_VIEWS_H
#define REFQL_TEST_VIEWS_H

#include <refql/crud.hpp>
#include <refql/pmr.hpp>
#include <refql/query.hpp>

namespace view_tests {

using bytes = std::vector<std::byte>;
using span = std::span<const std::byte>;

struct attachment
{
    [[=refql::primary_key{}]] int id;
    [[=refql::column{"display name"}]] std::string name;
    [[=refql::transient{}]] int local = 17;
    bytes content;
    std::optional<std::string> comment;
    std::optional<bytes> thumbnail;
    bool operator==(const attachment&) const = default;
};

struct summary { std::optional<std::string> comment; int id; };
struct mapped { bytes data; int key; };
struct broken_view { std::string name; };
using view = refql::view_t<attachment>;

static_assert(std::is_aggregate_v<view>);
static_assert(refql::record_descriptor<view>::members.size() == 5);
static_assert(std::same_as<decltype(view::id), int>);
static_assert(std::same_as<decltype(view::name), std::string_view>);
static_assert(std::same_as<decltype(view::content), span>);
static_assert(std::same_as<decltype(view::comment), std::optional<std::string_view>>);
static_assert(std::same_as<decltype(view::thumbnail), std::optional<span>>);

constexpr auto id = refql::field<^^attachment::id>;
constexpr auto name = refql::field<^^attachment::name>;
constexpr auto content = refql::field<^^attachment::content>;
constexpr auto comment = refql::field<^^attachment::comment>;

template<class DB, class Q>
concept accepts_views = requires(DB& db, Q q) { refql::for_each_view(db, q, [](const auto&) {}); };

void run(auto& db)
{
    using test::require;
    using refql::for_each_view;
    auto tx = require(db.begin_transaction());
    require(refql::create_table<attachment>(db));
    const bytes binary{std::byte{0}, std::byte{255}, std::byte{42}};
    const attachment data[] = {
        {1, "one", 17, {}, {}, {}},
        {2, "", 17, binary, "", bytes{}},
        {3, std::string(512, 'a'), 17, bytes(65536, std::byte{7}), "text", binary}
    };
    require(refql::insert_many(db, data, refql::without_keys));
    const auto ordered = refql::select<attachment>().order_by(id.ascending());
    std::vector<attachment> copies;
    require(for_each_view(db, ordered, [&](const view& row) {
        const auto& original = data[copies.size()];
        CHECK(row.name == original.name && std::ranges::equal(row.content, original.content));
        CHECK(row.comment.has_value() == original.comment.has_value());
        CHECK(row.thumbnail.has_value() == original.thumbnail.has_value());
        copies.push_back(refql::own(row));
    }));
    CHECK(std::ranges::equal(copies, data));

    // Materialize while the backend row is live, then access the owned
    // values after the cursor has stepped and closed.
    std::pmr::monotonic_buffer_resource arena;
    refql::pmr::vector<refql::pmr::record<attachment>> retained(&arena);
    require(for_each_view(db, ordered, [&](const view& row) {
        retained.push_back(refql::pmr::materialize(row, arena));
    }));
    CHECK(retained.size() == copies.size());
    for (std::size_t i = 0; i < retained.size(); ++i) {
        const auto& row = retained[i];
        CHECK(row.id == data[i].id && std::string_view(row.name) == data[i].name);
        CHECK(std::ranges::equal(row.content, data[i].content));
        CHECK(row.name.get_allocator().resource() == &arena);
        CHECK(row.content.get_allocator().resource() == &arena);
        CHECK(row.comment.has_value() == data[i].comment.has_value());
        CHECK(row.thumbnail.has_value() == data[i].thumbnail.has_value());
        if (row.comment) {
            CHECK(row.comment->get_allocator().resource() == &arena);
            CHECK(std::string_view(*row.comment) == *data[i].comment);
        }
        if (row.thumbnail) {
            CHECK(row.thumbnail->get_allocator().resource() == &arena);
            CHECK(std::ranges::equal(*row.thumbnail, *data[i].thumbnail));
        }
    }

    int calls = 0;
    require(for_each_view(db, ordered.limit(0), [&](const auto&) { ++calls; }));
    CHECK(calls == 0);
    require(for_each_view(db, ordered.project(content), [&](span value) {
        CHECK(refql::own(value) == data[calls++].content);
    }));
    CHECK(calls == 3);
    calls = 0;
    require(for_each_view(db, ordered.project(comment), [&](const std::optional<std::string_view>& text) {
        CHECK(refql::own(text) == data[calls++].comment);
    }));
    CHECK(calls == 3);
    auto tuple = ordered.dynamic().where(id > 1).project(id, name, comment);
    require(for_each_view(db, tuple, [&](const auto& values) -> refql::result<void> {
        auto [key, title, note] = refql::own(values);
        CHECK(title == data[key - 1].name && note == data[key - 1].comment);
        return {};
    }));
    require(for_each_view(db, ordered.project<summary>(), [&](const refql::view_t<summary>& item) {
        CHECK(item.comment == data[item.id - 1].comment);
    }));
    auto mapping = ordered.project<mapped>(refql::into<^^mapped::key>(id), refql::into<^^mapped::data>(content));
    require(for_each_view(db, mapping, [&](const refql::view_t<mapped>& item) {
        CHECK(refql::own(item).data == data[item.key - 1].content);
    }));
    auto runtime = require(ordered.project(require(ordered.resolve("id"))));
    static_assert(!accepts_views<decltype(db), decltype(runtime)>);
    auto q = ordered.dynamic().where(id > 0);
    auto plan = require(refql::prepare_select(db, q));
    CHECK(!plan.for_each_view(ordered.dynamic(), [](const view&) {}));
    calls = 0;
    require(plan.for_each_view(q, [&](const view&) {
        ++calls;
        CHECK(!plan.execute(q));
        return false;
    }));
    CHECK(calls == 1);
    auto failure = plan.for_each_view(q, [](const view&) -> refql::result<bool> {
        return refql::unexpected(refql::error{42, 42, "stop", "visitor"});
    });
    CHECK(!failure && failure.error().code == 42);
    try {
        require(plan.for_each_view(q, [](const view&) { throw 7; }));
        CHECK(false);
    } catch (int value) {
        CHECK(value == 7);
    }
    auto fresh = ordered.dynamic().where(id > 2);
    require(plan.for_each_view(fresh, [&](const view& item) { CHECK(item.id == 3); ++calls; }));
    CHECK(calls == 2);
    CHECK(require(plan.execute(q)) == copies);
    require(tx.rollback());
}

void invalid(auto& db)
{
    auto q = refql::select<broken_view>();
    auto failed = refql::for_each_view(db, q, [](const auto&) { CHECK(false); });
    CHECK(!failed && failed.error().message.contains("name"));
    test::require(db.execute("DELETE FROM broken_view WHERE 1 = 0"));
}

} // namespace view_tests

#endif // REFQL_TEST_VIEWS_H
