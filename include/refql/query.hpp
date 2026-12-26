#ifndef REFQL_QUERY_H
#define REFQL_QUERY_H

#include <refql/query/prepared_select.hpp>
#include <refql/query/mutation.hpp>

namespace refql {

/// Run a SELECT synchronously and return a vector of owning results. Decoding failures discard partial output.
template<class DB, detail::entity_query Query>
[[nodiscard]] auto execute(DB& db, const Query& query)
{
    return detail::execute_query<detail::retrieval::eager>(
        db, query, detail::record_projection<typename Query::entity_type>{});
}

/// Run a SELECT synchronously and return a vector of owning results. Decoding failures discard partial output.
template<class DB, class Query, class Projection>
[[nodiscard]] auto execute(DB& db, const projected_query<Query, Projection>& query)
{
    return detail::execute_query<detail::retrieval::eager>(db, query.base, query.projection);
}

/// Collect a runtime projection in an owning batch. Views borrow from the batch.
template<class DB, class Query, class T, class Scope>
[[nodiscard]] auto execute_batch(DB& db, const projected_query<Query, detail::dynamic_projection<T, Scope>>& query)
{
    return detail::execute_query<detail::retrieval::batch>(db, query.base, query.projection);
}

/// Open a single-pass result set. Bound values are consumed during opening. Later reads and close can fail.
template<class DB, detail::entity_query Query, class... Options>
    requires detail::cursor_backend<DB, Options...>
[[nodiscard]] auto stream(DB& db, const Query& query, const Options&... options)
{
    return detail::execute_query<detail::retrieval::lazy>(
        db, query, detail::record_projection<typename Query::entity_type>{}, options...);
}

/// Open a single-pass result set. Bound values are consumed during opening. Later reads and close can fail.
template<class DB, class Query, class Projection, class... Options>
    requires detail::cursor_backend<DB, Options...>
[[nodiscard]] auto stream(DB& db, const projected_query<Query, Projection>& query, const Options&... options)
{
    return detail::execute_query<detail::retrieval::lazy>(db, query.base, query.projection, options...);
}

/// Transfer the projection after successful opening when the query is disposable.
template<class DB, class Query, class Projection, class... Options>
    requires detail::cursor_backend<DB, Options...>
[[nodiscard]] auto stream(DB& db, projected_query<Query, Projection>&& query, const Options&... options)
{
    return detail::execute_query<detail::retrieval::lazy>(db, query.base, std::move(query.projection), options...);
}

/// Visit each row synchronously. Borrowed data expires on return from the callback.
/// Return false to stop, or return a checked result to propagate failures.
template<class DB, detail::entity_query Query, class Visitor, class... Options>
    requires detail::cursor_backend<DB, Options...>
          && detail::view_visitor<Visitor, detail::record_projection<typename Query::entity_type>>
[[nodiscard]] result<void> for_each_view(DB& db, const Query& query, Visitor&& visit, const Options&... options)
{
    return detail::execute_query<detail::retrieval::borrowed>(
        db, query, detail::record_projection<typename Query::entity_type>{}, visit, options...);
}

template<class DB, class Query, class Projection, class Visitor, class... Options>
    requires detail::cursor_backend<DB, Options...>
          && detail::view_visitor<Visitor, Projection>
[[nodiscard]] result<void> for_each_view(DB& db, const projected_query<Query, Projection>& query,
                                         Visitor&& visit, const Options&... options)
{
    return detail::execute_query<detail::retrieval::borrowed>(db, query.base, query.projection, visit, options...);
}

} // namespace refql

#endif // REFQL_QUERY_H
