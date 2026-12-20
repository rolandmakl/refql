#include "check.hpp"
#include "../shared/changes.hpp"

int main()
{
    auto db = test::open();
    changes::run(db);
    auto table = refql::entity_descriptor<changes::item>::metadata;
    const auto edits = bulk_change_limits(db, table, refql::crud_operation::update);
    const auto deletes = bulk_change_limits(db, table, refql::crud_operation::erase);
    CHECK(edits.maximum == 21845 && edits.preferred == 512);
    CHECK(deletes.maximum == 65535 && deletes.preferred == 512);
}
