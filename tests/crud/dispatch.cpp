// Include the generic definitions before declaring any backend operations.
#include <refql/crud.hpp>
#include "memory.hpp"

namespace memory {

template<class T>
refql::table_metadata describe_table(connection&, std::type_identity<T>)
{
    return refql::entity_descriptor<T>::metadata;
}

template<class T>
refql::result<T> read_value(const reader& in, int column)
{
    if (column != 0)
        return std::unexpected(refql::error{1, 1, "unexpected column", "read"});
    return in.key;
}

template<class T>
refql::result<T> read_record(const reader& in)
{
    return T{in.key, in.text};
}

} // namespace memory

struct [[=refql::table{"notes"}]] note
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    [[=refql::column{"body"}]] std::string text;
};

int main()
{
    memory::connection db;
    if (refql::insert(db, note{42, "hello"}).value() != 1)
        return 1;
    auto rows = refql::list<note>(db).value();
    return rows.size() == 1 && rows[0].id == 1 && rows[0].text == "hello" ? 0 : 1;
}
