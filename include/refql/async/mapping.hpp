#ifndef REFQL_ASYNC_MAPPING_H
#define REFQL_ASYNC_MAPPING_H

#include <refql/async.hpp>
#include <refql/crud.hpp>
#include <refql/query.hpp>
#include <refql/relationships.hpp>

namespace refql::async {

// Snapshot operands before enqueueing. Each callback uses the ordinary
// mapped operation so backend dispatch and result decoding stay identical.
template<crud_entity T, class C>
[[nodiscard]] auto insert(const pool<C>& workers, T object, submission_options options = {})
{
    return workers.schedule([object = std::move(object)](C& db) {
        return refql::insert(db, object);
    }, options);
}

template<crud_entity T, class C, class K>
    requires refql::detail::lookup_key<T, std::remove_cvref_t<K>> && std::constructible_from<key_type_t<T>, K>
[[nodiscard]] auto find(const pool<C>& workers, K&& key, submission_options options = {})
{
    return workers.schedule([key = key_type_t<T>(std::forward<K>(key))](C& db) {
        return refql::find<T>(db, key);
    }, options);
}

template<crud_entity T, class C>
[[nodiscard]] auto list(const pool<C>& workers, submission_options options = {})
{
    return workers.schedule([](C& db) { return refql::list<T>(db); }, options);
}

template<crud_entity T, class C>
    requires requires(C& db, const T& object) { refql::update(db, object); }
[[nodiscard]] auto update(const pool<C>& workers, T object, submission_options options = {})
{
    return workers.schedule([object = std::move(object)](C& db) {
        return refql::update(db, object);
    }, options);
}

template<crud_entity T, class C, class K>
    requires refql::detail::lookup_key<T, std::remove_cvref_t<K>> && std::constructible_from<key_type_t<T>, K>
[[nodiscard]] auto erase(const pool<C>& workers, K&& key, submission_options options = {})
{
    return workers.schedule([key = key_type_t<T>(std::forward<K>(key))](C& db) {
        return refql::erase<T>(db, key);
    }, options);
}

template<crud_entity T, class C, class Policy = refql::detail::default_bulk>
    requires (!std::same_as<Policy, pmr::memory_resource>)
          && requires(C& db, std::vector<T>& rows, Policy p) { refql::insert_many(db, rows, p); }
[[nodiscard]] auto insert_many(const pool<C>& workers, std::vector<T> rows, Policy policy = {},
                               submission_options options = {})
{
    return workers.schedule([rows = std::move(rows), policy = std::move(policy)](C& db) mutable {
        return refql::insert_many(db, rows, policy);
    }, options);
}

template<crud_entity T, class C, class Policy = refql::detail::default_bulk>
    requires (!std::same_as<Policy, pmr::memory_resource>)
          && requires(C& db, std::vector<key_type_t<T>>& keys, Policy p) { refql::find_many<T>(db, keys, p); }
[[nodiscard]] auto find_many(const pool<C>& workers, std::vector<key_type_t<T>> keys, Policy policy = {},
                             submission_options options = {})
{
    return workers.schedule([keys = std::move(keys), policy = std::move(policy)](C& db) mutable {
        return refql::find_many<T>(db, keys, policy);
    }, options);
}

template<crud_entity T, class C, class Policy = refql::detail::default_bulk>
    requires requires(C& db, std::vector<T>& rows, Policy p) { refql::update_many(db, rows, p); }
[[nodiscard]] auto update_many(const pool<C>& workers, std::vector<T> rows, Policy policy = {},
                               submission_options options = {})
{
    return workers.schedule([rows = std::move(rows), policy = std::move(policy)](C& db) mutable {
        return refql::update_many(db, rows, policy);
    }, options);
}

template<crud_entity T, class C, class Policy = refql::detail::default_bulk>
    requires requires(C& db, std::vector<key_type_t<T>>& keys, Policy p) { refql::erase_many<T>(db, keys, p); }
[[nodiscard]] auto erase_many(const pool<C>& workers, std::vector<key_type_t<T>> keys, Policy policy = {},
                              submission_options options = {})
{
    return workers.schedule([keys = std::move(keys), policy = std::move(policy)](C& db) mutable {
        return refql::erase_many<T>(db, keys, policy);
    }, options);
}

template<class C, class Query>
    requires requires(C& db, const Query& query) { refql::execute(db, query); }
[[nodiscard]] auto execute(const pool<C>& workers, Query query, submission_options options = {})
{
    return workers.schedule([query = std::move(query), deadline = options.deadline](C& db, std::stop_token stop) {
        if constexpr (refql::detail::hierarchy_query<Query>) {
            auto result = refql::execute(db, query, refql::detail::ordinary_storage{}, stop);
            return detail::finish_stoppable<Query>(std::move(result), deadline);
        } else {
            return refql::execute(db, query);
        }
    }, options);
}

template<class C, class Query>
    requires requires(C& db, const Query& query) { refql::execute_batch(db, query); }
[[nodiscard]] auto execute_batch(const pool<C>& workers, Query query, submission_options options = {})
{
    return workers.schedule([query = std::move(query)](C& db) {
        return refql::execute_batch(db, query);
    }, options);
}

template<crud_entity T, class C>
    requires requires(C& db) { refql::prepare_insert<T>(db); }
[[nodiscard]] auto prepare_insert(const pool<C>& workers, submission_options options = {})
{
    return async::prepare(workers, [](C& db) { return refql::prepare_insert<T>(db); }, options);
}

template<crud_entity T, class C>
    requires requires(C& db) { refql::prepare_find<T>(db); }
[[nodiscard]] auto prepare_find(const pool<C>& workers, submission_options options = {})
{
    return async::prepare(workers, [](C& db) { return refql::prepare_find<T>(db); }, options);
}

template<crud_entity T, class C>
    requires requires(C& db) { refql::prepare_list<T>(db); }
[[nodiscard]] auto prepare_list(const pool<C>& workers, submission_options options = {})
{
    return async::prepare(workers, [](C& db) { return refql::prepare_list<T>(db); }, options);
}

template<crud_entity T, class C>
    requires requires(C& db) { refql::prepare_update<T>(db); }
[[nodiscard]] auto prepare_update(const pool<C>& workers, submission_options options = {})
{
    return async::prepare(workers, [](C& db) { return refql::prepare_update<T>(db); }, options);
}

template<crud_entity T, class C>
    requires requires(C& db) { refql::prepare_erase<T>(db); }
[[nodiscard]] auto prepare_erase(const pool<C>& workers, submission_options options = {})
{
    return async::prepare(workers, [](C& db) { return refql::prepare_erase<T>(db); }, options);
}

template<crud_entity T, class C, class Policy = refql::detail::default_bulk>
    requires requires(C& db, Policy p) { refql::prepare_insert_many<T>(db, std::size_t{}, p); }
[[nodiscard]] auto prepare_insert_many(const pool<C>& workers, std::size_t count, Policy policy = {},
                                       submission_options options = {})
{
    return async::prepare(workers, [count, policy = std::move(policy)](C& db) {
        return refql::prepare_insert_many<T>(db, count, policy);
    }, options);
}

template<crud_entity T, class C, class Policy = refql::detail::default_bulk>
    requires requires(C& db, Policy p) { refql::prepare_find_many<T>(db, std::size_t{}, p); }
[[nodiscard]] auto prepare_find_many(const pool<C>& workers, std::size_t count, Policy policy = {},
                                       submission_options options = {})
{
    return async::prepare(workers, [count, policy = std::move(policy)](C& db) {
        return refql::prepare_find_many<T>(db, count, policy);
    }, options);
}

template<crud_entity T, class C, class Policy = refql::detail::default_bulk>
    requires requires(C& db, Policy p) { refql::prepare_update_many<T>(db, std::size_t{}, p); }
[[nodiscard]] auto prepare_update_many(const pool<C>& workers, std::size_t count, Policy policy = {},
                                       submission_options options = {})
{
    return async::prepare(workers, [count, policy = std::move(policy)](C& db) {
        return refql::prepare_update_many<T>(db, count, policy);
    }, options);
}

template<crud_entity T, class C, class Policy = refql::detail::default_bulk>
    requires requires(C& db, Policy p) { refql::prepare_erase_many<T>(db, std::size_t{}, p); }
[[nodiscard]] auto prepare_erase_many(const pool<C>& workers, std::size_t count, Policy policy = {},
                                       submission_options options = {})
{
    return async::prepare(workers, [count, policy = std::move(policy)](C& db) {
        return refql::prepare_erase_many<T>(db, count, policy);
    }, options);
}

template<class C, class Query>
    requires requires(C& db, const Query& query) { refql::prepare_select(db, query); }
[[nodiscard]] auto prepare_select(const pool<C>& workers, Query query, submission_options options = {})
{
    return async::prepare(workers, [query = std::move(query)](C& db) {
        return refql::prepare_select(db, query);
    }, options);
}

template<class C, refql::detail::insert_statement Query>
[[nodiscard]] auto prepare_insert(const pool<C>& workers, Query query, submission_options options = {})
{
    return async::prepare(workers, [query = std::move(query)](C& db) {
        return refql::prepare_insert(db, query);
    }, options);
}

template<class C, class Query>
    requires requires(C& db, const Query& query) { refql::prepare_update(db, query); }
[[nodiscard]] auto prepare_update(const pool<C>& workers, Query query, submission_options options = {})
{
    return async::prepare(workers, [query = std::move(query)](C& db) {
        return refql::prepare_update(db, query);
    }, options);
}

template<class C, class Query>
    requires requires(C& db, const Query& query) { refql::prepare_erase(db, query); }
[[nodiscard]] auto prepare_erase(const pool<C>& workers, Query query, submission_options options = {})
{
    return async::prepare(workers, [query = std::move(query)](C& db) {
        return refql::prepare_erase(db, query);
    }, options);
}

template<class C, class Query, class... Options>
    requires requires(C& db, const Query& q, const Options&... args) { refql::stream(db, q, args...); }
[[nodiscard]] auto stream(const pool<C>& workers, Query query, stream_options options = {}, Options... args)
{
    return stream_from(workers, [query = std::move(query), ... args = std::move(args)](C& db) {
        return refql::stream(db, query, args...);
    }, options);
}

template<class C, class Plan, class Query, class... Options>
    requires requires(Plan& plan, const Query& q, const Options&... args) { plan.stream(q, args...); }
[[nodiscard]] auto stream(const prepared<C, Plan>& source, Query query, stream_options options = {}, Options... args)
{
    return stream_from(source, [query = std::move(query), ... args = std::move(args)](Plan& plan) {
        return plan.stream(query, args...);
    }, options);
}

// The job borrows only the resource. Inputs retain their usual snapshot semantics.
template<crud_entity T, class C, class K>
    requires refql::detail::lookup_key<T, std::remove_cvref_t<K>> && std::constructible_from<key_type_t<T>, K>
[[nodiscard]] auto find(const pool<C>& workers, K&& key, pmr::memory_resource memory, submission_options options = {})
{
    return workers.schedule([key = key_type_t<T>(std::forward<K>(key)), memory](C& db) {
        return refql::find<T>(db, key, memory);
    }, options);
}

template<crud_entity T, class C>
[[nodiscard]] auto list(const pool<C>& workers, pmr::memory_resource memory, submission_options options = {})
{
    return workers.schedule([memory](C& db) { return refql::list<T>(db, memory); }, options);
}

template<crud_entity T, class C, class Policy = refql::detail::default_bulk>
    requires requires(C& db, std::vector<T>& rows, pmr::memory_resource m, Policy p) { refql::insert_many(db, rows, m, p); }
[[nodiscard]] auto insert_many(const pool<C>& workers, std::vector<T> rows, pmr::memory_resource memory,
                               Policy policy = {}, submission_options options = {})
{
    return workers.schedule([rows = std::move(rows), memory, policy = std::move(policy)](C& db) {
        return refql::insert_many(db, rows, memory, policy);
    }, options);
}

template<crud_entity T, class C, class Policy = refql::detail::default_bulk>
    requires refql::detail::lookup_policy<T, C, Policy>
[[nodiscard]] auto find_many(const pool<C>& workers, std::vector<key_type_t<T>> keys, pmr::memory_resource memory,
                             Policy policy = {}, submission_options options = {})
{
    return workers.schedule([keys = std::move(keys), memory, policy = std::move(policy)](C& db) {
        return refql::find_many<T>(db, keys, memory, policy);
    }, options);
}

template<class C, class Query>
    requires requires(C& db, const Query& query, pmr::memory_resource memory) { refql::execute(db, query, memory); }
[[nodiscard]] auto execute(const pool<C>& workers, Query query, pmr::memory_resource memory, submission_options options = {})
{
    return workers.schedule([query = std::move(query), memory, deadline = options.deadline](C& db, std::stop_token stop) {
        if constexpr (refql::detail::hierarchy_query<Query>) {
            auto result = refql::execute(db, query, memory, stop);
            return detail::finish_stoppable<Query>(std::move(result), deadline);
        } else {
            return refql::execute(db, query, memory);
        }
    }, options);
}

template<class C, refql::detail::read_query Query>
    requires refql::detail::batch_projection<refql::detail::output_of_t<Query>>
[[nodiscard]] auto execute_batch(const pool<C>& workers, Query query, pmr::memory_resource memory,
                                 submission_options options = {})
{
    return workers.schedule([query = std::move(query), memory](C& db) {
        return refql::execute_batch(db, query, memory);
    }, options);
}

} // namespace refql::async

#endif // REFQL_ASYNC_MAPPING_H
