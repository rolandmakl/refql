#ifndef REFQL_SQLITE_NATIVE_MAPPING_H
#define REFQL_SQLITE_NATIVE_MAPPING_H

#include <refql/sqlite/schema.hpp>
#include <refql/sqlite/maintenance.hpp>
#include <refql/sqlite/storage.hpp>
#include <refql/query/combination.hpp>

namespace refql::sqlite {

template<std::meta::info Member, class Role>
    requires table_entity<typename field_expression<Member, Role>::owner_type>
          && (codec<typename field_expression<Member, Role>::value_type>::storage == storage_class::blob)
[[nodiscard]] result<blob> open_blob(connection& db, field_expression<Member, Role>, std::int64_t rowid,
                                     blob_access mode = blob_access::read_only)
{
    using record = typename field_expression<Member, Role>::owner_type;
    return open_blob(db, sql_name_of<record>(), sql_name_of(Member), rowid, mode);
}

namespace detail {
result<statement> prepare_plan(connection&, select_description);
}

template<refql::detail::read_query Q>
[[nodiscard]] result<query_plan> explain_query_plan(connection& db, const Q& query)
{
    return refql::detail::describe_read(db, query, [&](select_description description) -> result<query_plan> {
        auto stmt = detail::prepare_plan(db, description);
        if (!stmt)
            return refql::unexpected(stmt.error());
        refql::detail::read_bindings<Q> bindings{query};
        auto write = refql::detail::query_writer(bindings, "explain");
        if (auto bound = write(*stmt); !bound)
            return refql::unexpected(bound.error());
        return detail::read_plan(*stmt);
    });
}

} // namespace refql::sqlite

#endif // REFQL_SQLITE_NATIVE_MAPPING_H
