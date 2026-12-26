#ifndef REFQL_TEST_MAPPING_H
#define REFQL_TEST_MAPPING_H

#include <refql/reflection/entity.hpp>

namespace contract {

struct entry
{
    [[=refql::column{"display name"}]] std::string name;
    [[=refql::transient{}]] int scratch = 7;
    std::optional<int> score;
};

template<class Writer, class Run>
void mapping(Writer& writer, Run run)
{
    using test::require;
    entry value{"Ada", 44, {}};
    require(bind_record(writer, value));
    value.name = "changed";
    run([&](const auto& row) {
        auto decoded = require(read_record<entry>(row));
        CHECK(decoded.name == "Ada" && decoded.scratch == 7 && !decoded.score);
    });
}

} // namespace contract

#endif // REFQL_TEST_MAPPING_H
