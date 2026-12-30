#ifndef REFQL_POSTGRES_OPERATIONS_H
#define REFQL_POSTGRES_OPERATIONS_H

#include <refql/operations.hpp>
#include <refql/postgres/codec.hpp>
#include <refql/postgres/policy.hpp>

namespace refql::postgres {

[[nodiscard]] result<void> execute_create_view(connection&, std::string_view name,
    std::span<const std::string_view> columns, select_description);

struct table_definition : table_metadata
{
    std::span<const data_type> types;
};

// A reusable COPY plan retains its session and SQL, never an open COPY exchange.
class copy_insert
{
    std::shared_ptr<detail::connection_state> state_;
    std::string target_;
    std::string sql_;
    std::vector<std::pair<std::string, unsigned>> columns_;
    explicit copy_insert(connection&, table_definition);
    result<std::int64_t> run(streamed_insert_request<parameter_list>);

public:
    REFQL_COPY_PROTECTOR(copy_insert);
    copy_insert(copy_insert&&) noexcept = default;
    copy_insert& operator=(copy_insert&&) = delete;
    static result<copy_insert> prepare(connection&, table_definition);

    friend result<std::int64_t> execute_streamed_insert(copy_insert& plan,
                                                        streamed_insert_request<parameter_list> request)
    {
        return plan.run(request);
    }
};

template<class... P>
    requires (sizeof...(P) == 2) && policy_set<P...>::template contains<binary_copy>
          && policy_set<P...>::template contains<without_keys_t>
[[nodiscard]] result<copy_insert> prepare_streamed_insert(connection& db, table_definition table,
                                                          const policy_set<P...>&)
{
    return copy_insert::prepare(db, table);
}

class pipelined_insert
{
    prepared_statement stmt_;
    std::size_t window_;
    pipelined_insert(prepared_statement&& stmt, std::size_t window)
        : stmt_(std::move(stmt)), window_(window) {}
    friend result<pipelined_insert> prepare_ordered_insert(connection&, table_metadata, pipelined, ordered_use);
    friend result<void> execute_ordered_insert(pipelined_insert&, ordered_insert_request<parameter_list, row_view>);

public:
    REFQL_COPY_PROTECTOR(pipelined_insert);
    pipelined_insert(pipelined_insert&&) noexcept = default;
    pipelined_insert& operator=(pipelined_insert&&) = delete;
};

[[nodiscard]] result<pipelined_insert> prepare_ordered_insert(connection&, table_metadata, pipelined, ordered_use);
[[nodiscard]] result<void> execute_ordered_insert(pipelined_insert&, ordered_insert_request<parameter_list, row_view>);

// Accept exactly the supported set. Never discard unknown modifiers.
[[nodiscard]] inline result<pipelined_insert> prepare_ordered_insert(
    connection& db, table_metadata table, const policy_set<pipelined>& options, ordered_use use)
{
    return prepare_ordered_insert(db, table, options.get<pipelined>(), use);
}

[[nodiscard]] result<prepared_statement> prepare_insert_handle(connection&, insert_description);
[[nodiscard]] result<prepared_statement> prepare_mutation_handle(connection&, mutation_description);
[[nodiscard]] result<std::int64_t> execute_mutation(connection&, mutation_request<parameter_list>);
[[nodiscard]] result<std::int64_t> execute_mutation(prepared_statement&, mutation_request<parameter_list>);

namespace detail {

struct single_write
{
    prepared_statement statement;
};

[[nodiscard]] result<void> execute_select(single_write&, select_request<parameter_list, row_view>);
[[nodiscard]] result<std::int64_t> execute_mutation(single_write&, mutation_request<parameter_list>);

} // namespace detail

[[nodiscard]] inline detail::single_write consume_write_handle(prepared_statement&& statement)
{
    return {std::move(statement)};
}

namespace detail {

template<class P, class Strategy>
concept group_options = std::same_as<P, Strategy> || std::same_as<P, policy_set<Strategy>>
    || std::same_as<P, policy_set<Strategy, batch_size>>
    || std::same_as<P, policy_set<batch_size, Strategy>>;

enum class group_method { ordinary, lateral, prefilter };

result<prepared_statement> prepare_prefiltered_update(connection&, table_definition, std::size_t);
result<prepared_statement> prepare_lateral_find(connection&, table_definition, std::size_t);

} // namespace detail

// A synchronous one-shot operation borrows the connection and metadata.
struct direct_key_group
{
    connection& db;
    table_definition table;
    std::size_t count;
    detail::group_method method = detail::group_method::ordinary;
};

[[nodiscard]] inline direct_key_group direct_bulk_change(connection& db, table_definition table,
                                                         crud_operation, std::size_t count)
{
    return {db, table, count};
}

// The common group planner has already applied the optional batch size.
[[nodiscard]] inline direct_key_group direct_bulk_find(connection& db, table_definition table, std::size_t count,
                                                        const detail::group_options<lateral_lookup> auto&)
{
    return {db, table, count, detail::group_method::lateral};
}

[[nodiscard]] inline result<prepared_statement> prepare_bulk_find(connection& db, table_definition table,
                                                                  std::size_t count,
                                                                  const detail::group_options<lateral_lookup> auto&)
{
    return detail::prepare_lateral_find(db, table, count);
}

template<refql::detail::integer_value Key>
[[nodiscard]] inline direct_key_group direct_bulk_update(
    connection& db, table_definition table, std::size_t count,
    const detail::group_options<key_prefilter> auto&, std::type_identity<Key>)
{
    return {db, table, count, detail::group_method::prefilter};
}

template<refql::detail::integer_value Key>
[[nodiscard]] inline result<prepared_statement> prepare_bulk_update(
    connection& db, table_definition table, std::size_t count,
    const detail::group_options<key_prefilter> auto&, std::type_identity<Key>)
{
    return detail::prepare_prefiltered_update(db, table, count);
}

[[nodiscard]] result<void> execute_bulk_find(direct_key_group&, bulk_find_request<parameter_list, row_view>);
[[nodiscard]] result<std::int64_t> execute_update(direct_key_group&, update_request<parameter_list>);
[[nodiscard]] result<std::int64_t> execute_erase(direct_key_group&, erase_request<parameter_list>);

[[nodiscard]] result<void> execute_bulk_find(prepared_statement&, bulk_find_request<parameter_list, row_view>);
[[nodiscard]] change_limits bulk_change_limits(connection&, table_metadata, crud_operation);
[[nodiscard]] result<prepared_statement> prepare_bulk_change(connection&, table_definition, crud_operation, std::size_t);
[[nodiscard]] std::size_t preferred_bulk_insert_size(connection&, table_metadata, bulk_output);
[[nodiscard]] std::size_t bulk_insert_limit(connection&, table_metadata);
[[nodiscard]] result<prepared_statement> prepare_bulk_insert(connection&, table_metadata, std::size_t count);
[[nodiscard]] std::size_t bulk_insert_limit(connection&, table_metadata, bulk_output);
[[nodiscard]] result<prepared_statement> prepare_bulk_insert(connection&, table_metadata, std::size_t count, bulk_output);
[[nodiscard]] result<std::int64_t> execute_bulk_insert_without_keys(prepared_statement&, bulk_count_request<parameter_list>);
[[nodiscard]] result<std::int64_t> execute_bulk_insert_without_keys(connection&, bulk_count_request<parameter_list>);
[[nodiscard]] result<void> execute_bulk_insert(prepared_statement&, bulk_insert_request<parameter_list, row_view>);
[[nodiscard]] result<void> execute_bulk_insert(connection&, bulk_insert_request<parameter_list, row_view>);

[[nodiscard]] result<prepared_statement> prepare_crud(connection&, table_metadata, crud_operation);
[[nodiscard]] result<void> execute_insert(prepared_statement&, insert_request<parameter_list, row_view>);
[[nodiscard]] result<void> execute_find(prepared_statement&, find_request<parameter_list, row_view>);
[[nodiscard]] result<void> execute_list(prepared_statement&, list_request<row_view>);
[[nodiscard]] result<std::int64_t> execute_update(prepared_statement&, update_request<parameter_list>);
[[nodiscard]] result<std::int64_t> execute_erase(prepared_statement&, erase_request<parameter_list>);

[[nodiscard]] result<void> execute_insert(connection&, insert_request<parameter_list, row_view>);
[[nodiscard]] result<void> execute_find(connection&, find_request<parameter_list, row_view>);
[[nodiscard]] result<void> execute_list(connection&, list_request<row_view>);
[[nodiscard]] result<std::int64_t> execute_update(connection&, update_request<parameter_list>);
[[nodiscard]] result<std::int64_t> execute_erase(connection&, erase_request<parameter_list>);

[[nodiscard]] std::size_t relationship_capacity(connection&);
[[nodiscard]] result<prepared_statement> prepare_relationship(connection&, table_definition, relationship_request);
[[nodiscard]] result<prepared_statement> prepare_select_handle(connection&, select_description);
[[nodiscard]] result<void> execute_select(prepared_statement&, select_request<parameter_list, row_view>);
[[nodiscard]] result<void> execute_select(connection&, select_request<parameter_list, row_view>);

class cursor
{
    std::shared_ptr<detail::connection_state> state_;
    std::optional<result_buffer> current_;
    // Stable across cursor moves. A new result expires the previous
    // weak owner before this position is reused.
    struct chunk_position
    {
        int index = 0;
        int count = 0;
        std::chrono::microseconds wait{};
    };
    std::unique_ptr<chunk_position> chunk_;
    explicit cursor(const std::shared_ptr<detail::connection_state>& state) : state_(state) {}
    static result<cursor> start(auto& target, const parameter_list&, chunked, active_wait,
                                const char* sql = nullptr);
    result<row_view> chunk_row();
    pg_result* drain() noexcept;
    void accept(pg_result* data)
    {
        current_ = result_buffer(data);
        if (chunk_)
            current_->cache_binary_types();
    }

    friend result<cursor> open_select(prepared_statement&, open_select_request<parameter_list>, chunked, active_wait);
    friend result<cursor> open_select(connection&, open_select_request<parameter_list>, chunked, active_wait);
    friend result<std::optional<row_view>> next_row(cursor&);
    friend result<void> close_cursor(cursor&);

public:
    REFQL_COPY_PROTECTOR(cursor);
    cursor(cursor&&) noexcept = default;
    cursor& operator=(cursor&&) = delete;
    ~cursor() noexcept;
};

[[nodiscard]] result<cursor> open_select(prepared_statement&, open_select_request<parameter_list>);
[[nodiscard]] result<cursor> open_select(connection&, open_select_request<parameter_list>);
[[nodiscard]] result<cursor> open_select(prepared_statement&, open_select_request<parameter_list>, chunked);
[[nodiscard]] result<cursor> open_select(prepared_statement&, open_select_request<parameter_list>, chunked, active_wait);
[[nodiscard]] result<cursor> open_select(connection&, open_select_request<parameter_list>, chunked);
[[nodiscard]] result<cursor> open_select(connection&, open_select_request<parameter_list>, chunked, active_wait);

template<class Target> requires (std::same_as<Target, connection> || std::same_as<Target, prepared_statement>)
[[nodiscard]] result<cursor> open_select(Target& target, open_select_request<parameter_list> request,
                                          const policy_set<chunked>& options)
{
    return open_select(target, request, options.get<chunked>());
}

template<class Target, class... P>
    requires (std::same_as<Target, connection> || std::same_as<Target, prepared_statement>)
          && (sizeof...(P) == 2) && policy_set<P...>::template contains<chunked>
          && policy_set<P...>::template contains<active_wait>
[[nodiscard]] result<cursor> open_select(Target& target, open_select_request<parameter_list> request,
                                          const policy_set<P...>& options)
{
    return open_select(target, request, options.template get<chunked>(), options.template get<active_wait>());
}

[[nodiscard]] result<std::optional<row_view>> next_row(cursor&);
[[nodiscard]] result<void> close_cursor(cursor&);

} // namespace refql::postgres

#endif // REFQL_POSTGRES_OPERATIONS_H
