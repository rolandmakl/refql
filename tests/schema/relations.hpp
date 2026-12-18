#pragma once

#include <string>
#include <refql/reflection/entity.hpp>

namespace fixtures {

struct [[=refql::table{"group\"s"}]] group
{
    [[=refql::primary_key{}, =refql::column{"group id"}]] int id;
    [[=refql::unique{}]] std::string code;
    int rank;
};

struct membership
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^group::id}, =refql::indexed{}]] int owner;
    [[=refql::foreign_key{.target = ^^group::code,
                           .on_delete = refql::referential_action::set_null,
                           .on_update = refql::referential_action::cascade}]]
    std::optional<std::string> sponsor;
};

} // namespace fixtures
