#include <refql/crud.hpp>
#include <refql/query.hpp>

namespace {

struct [[=refql::table{"odd table"}]] record
{
    [[=refql::column{"a\"b"}]] int id;
    int value;
};

struct [[=refql::sql_view{"v"}]] summary
{
    [[=refql::column{"total"}]] int count;
};

struct plain { int id; };
using alias = record;

static_assert(refql::sql_name_of(^^plain) == "plain");
static_assert(refql::sql_name_of(^^record) == "odd table");
static_assert(refql::sql_name_of(^^alias) == "odd table");
static_assert(refql::sql_name_of<summary>() == "v");
static_assert(refql::sql_name_of(^^record::id) == "a\"b");
static_assert(refql::sql_name_of(refql::field<^^record::value>) == "value");
static_assert(refql::sql_name_of(refql::source<summary>.column<^^summary::count>()) == "total");

template<class T> concept mutable_record = requires { refql::update<T>(); };
template<class T> concept erasable_record = requires { refql::erase<T>(); };
template<class T> concept runtime_update = requires { refql::dynamic_update<T>(); };
template<class T> concept runtime_erase = requires { refql::dynamic_erase<T>(); };
template<class T> concept creatable = requires(int& db) { refql::create_table<T>(db); };

static_assert(mutable_record<plain> && !mutable_record<summary> && !erasable_record<summary>);
static_assert(!runtime_update<summary> && !runtime_erase<summary>);
static_assert(!refql::crud_entity<summary> && !creatable<summary>);

} // namespace

int main()
{
    record value{};
    static_assert(refql::sql_name_of(value) == "odd table");
    static_assert(refql::sql_name_of(^^value) == "odd table");
}
