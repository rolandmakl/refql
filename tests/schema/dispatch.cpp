#include <refql/schema.hpp>

// Exercise the existing ADL boundary without SQLite or a new backend operation.
namespace inspection {

struct connection
{
    std::vector<std::string> calls;
};

template<class T>
auto describe_table(connection&, std::type_identity<T>)
{
    return refql::entity_descriptor<T>::metadata;
}

refql::result<refql::schema_report> execute_validate_table(connection& db, refql::table_metadata table,
                                                           refql::validation_mode mode)
{
    db.calls.emplace_back(table.name);
    if (mode != refql::validation_mode::compatible)
        return refql::unexpected(refql::error{1, 1, "wrong validation mode", "inspect"});
    if (table.name == "broken")
        return refql::unexpected(refql::error{2, 42, "failed inspection", "inspect"});
    return refql::schema_report{std::string(table.name),
        {{refql::schema_issue_kind::missing_table, {}, "table", "missing"}}};
}

} // namespace inspection

struct missing { int id; };
struct broken { int id; };
struct last { int id; };

template<class... Ts>
concept inspectable = requires(inspection::connection& db) { refql::validate_schema<Ts...>(db); };

static_assert(inspectable<missing> && inspectable<missing, broken>);
static_assert(!inspectable<> && !inspectable<missing, int>);

int main()
{
    inspection::connection db;
    auto result = refql::validate_schema<missing, broken, last>(db, refql::validation_mode::compatible);
    return !result && result.error().extended_code == 42
        && db.calls == std::vector<std::string>{"missing", "broken"} ? 0 : 1;
}
