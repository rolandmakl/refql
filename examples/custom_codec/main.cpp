#include "../common.hpp"
#include <refql/crud.hpp>

struct rating { int stars; };

refql::result<rating> from_integer(int n)
{
    if (n < 1 || n > 5)
        return backend::codec_error("expected one to five stars");
    return rating{n};
}

#ifdef EXAMPLE_POSTGRES
template<>
struct refql::postgres::codec<rating>
{
    static constexpr auto type = data_type::integer;
    static result<std::string> encode(rating value)
    {
        if (auto checked = from_integer(value.stars); !checked)
            return refql::unexpected(checked.error());
        return codec<int>::encode(value.stars);
    }
    static result<rating> decode(std::string_view bytes)
    {
        return codec<int>::decode(bytes).and_then(from_integer);
    }
};
#else
template<>
struct refql::sqlite::codec<rating>
{
    static constexpr auto storage = storage_class::integer;
    static result<void> bind(statement& stmt, int slot, rating value)
    {
        if (auto checked = from_integer(value.stars); !checked)
            return refql::unexpected(checked.error());
        return bind_value(stmt, slot, value.stars);
    }
    static result<rating> read(const row_view& row, int column)
    {
        return read_value<int>(row, column).and_then(from_integer);
    }
};
#endif

struct [[=refql::table{"demo_reviews"}]] review
{
    [[=refql::primary_key{}]] int id;
    rating score;
};

int main()
{
    return demo::run([](auto& db) {
        demo::require(refql::create_table<review>(db));
        demo::check(!refql::insert(db, review{1, {6}}));
        demo::require(refql::insert(db, review{1, {4}}));
        auto saved = demo::require(refql::find<review>(db, 1)).value();
        demo::check(saved.score.stars == 4);
        std::cout << saved.score.stars << " stars\n";
    });
}
