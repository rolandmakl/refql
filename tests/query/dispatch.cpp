// The backend declarations come after the generic execute template.
#include <refql/query.hpp>
#include "range.hpp"

namespace numbers {

template<class T>
refql::table_metadata describe_table(connection&, std::type_identity<T>)
{
    return refql::entity_descriptor<T>::metadata;
}

template<class T>
refql::result<T> read_record(const reader& in)
{
    return T{in.value};
}

} // namespace numbers

struct sample
{
    [[=refql::column{"number"}]] std::int64_t value;
};

int main()
{
    auto value = refql::field<^^sample::value>;
    auto query = refql::select<sample>().where(value >= 3 && value < 7).limit(2);
    numbers::connection db{{1, 7, 4, 3, 5}};
    auto rows = refql::execute(db, query).value();
    if (rows.size() != 2 || rows[0].value != 4 || rows[1].value != 3)
        return 1;
    auto selected = refql::dynamic_field<sample>::resolve("number").value();
    auto dynamic = refql::dynamic_select<sample>();
    dynamic.where(selected.greater_equal(3).value()).where(value < 7).limit(2);
    auto result = refql::execute(db, dynamic).value();
    return result.size() == 2 && result[0].value == 4 && result[1].value == 3 ? 0 : 1;
}
