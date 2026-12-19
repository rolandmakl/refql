#include "../sqlite/check.hpp"
#include "../shared/batch.hpp"

struct token
{
    static inline int live = 0;
    int number;
    explicit token(int n) : number(n) { ++live; }
    ~token() { --live; }
};

struct resource
{
    int id;
    std::unique_ptr<token> value;
};

template<>
struct refql::sqlite::codec<std::unique_ptr<token>>
{
    static constexpr auto storage = storage_class::integer;
    static result<void> bind(statement& stmt, int index, const std::unique_ptr<token>& value)
    {
        return bind_value(stmt, index, value->number);
    }

    static result<std::unique_ptr<token>> read(const row_view& row, int index)
    {
        return read_value<int>(row, index).transform([](int n) { return std::make_unique<token>(n); });
    }
};

template<class R>
concept can_own = requires(const R& view) { view.own(); };

void move_only()
{
    using test::require;
    auto db = require(refql::sqlite::connection::open(":memory:"));
    require(db.execute("CREATE TABLE resource(id, value)"));
    require(db.execute("WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<600) "
                       "INSERT INTO resource SELECT i,i FROM seq"));
    constexpr auto id = refql::field<^^resource::id>;
    constexpr auto value = refql::field<^^resource::value>;
    auto base = refql::select<resource>().order_by(id.ascending());
    auto query = require(base.project(require(base.resolve("id")), require(base.resolve("value"))));
    auto slot = require(query.projection.locate(value));
    static_assert(!can_own<refql::dynamic_row_view<resource>>);
    static_assert(!batch_test::borrows<refql::dynamic_row<batch_test::item>&, decltype(slot)>);
    {
        auto rows = require(refql::execute_batch(db, query));
        auto last = rows[599];
        CHECK(token::live == 600 && require(last.get(id)) == 600);
        CHECK(require(last.get_ref(slot)).get()->number == 600);
    }
    CHECK(token::live == 0);
    require(db.execute("UPDATE resource SET value='bad' WHERE id=599"));
    auto failed = refql::execute_batch(db, query);
    CHECK(!failed && failed.error().message.contains("value") && token::live == 0);
}

int main()
{
    batch_test::verify([] { return test::require(refql::sqlite::connection::open(":memory:")); });
    move_only();
}
