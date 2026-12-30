#ifndef REFQL_OPERATIONS_H
#define REFQL_OPERATIONS_H

#include <concepts>
#include <memory>
#include <type_traits>

#include <refql/error.hpp>
#include <refql/metadata.hpp>
#include <refql/query/description.hpp>

namespace refql {

// C++20, non-owning and synchronous. Only named callbacks can be borrowed.
// The constructor pairs each object with its own typed invocation function.
template<class Argument>
class operation_callback
{
public:
    template<class F>
        requires (!std::same_as<std::remove_cvref_t<F>, operation_callback>)
              && std::is_invocable_r_v<result<void>, const F&, Argument&>
    operation_callback(F& function) noexcept
        : object_(std::addressof(function)),
          invoke_([](const void* object, Argument& arg) {
              return (*static_cast<const F*>(object))(arg);
          })
    { }

    [[nodiscard]] result<void> operator()(Argument& arg) const
    {
        return invoke_(object_, arg);
    }

private:
    const void* object_;
    result<void> (*invoke_)(const void*, Argument&);
};

enum class crud_operation { insert, find, list, update, erase };

template<class Writer, class Reader>
struct insert_request
{
    table_metadata table;
    operation_callback<Writer> write;
    operation_callback<const Reader> read_key;
};

// A separate writer starting at slot one for each input. A successful
// execution delivers exactly one key per input in the original order.
enum class ordered_use { immediate, prepared };

template<class Writer>
struct indexed_input
{
    std::size_t index;
    Writer& writer;
};

template<class Writer, class Reader>
struct ordered_insert_request
{
    std::size_t count;
    operation_callback<indexed_input<Writer>> write;
    operation_callback<const Reader> read_key;
};

// A backend can consume a count-only insert as a stream of individual rows.
template<class Writer>
struct streamed_insert_request
{
    std::size_t count;
    operation_callback<indexed_input<Writer>> write;
};

struct change_limits
{
    std::size_t maximum;
    std::size_t preferred;
};

enum class bulk_output { keys, count };

// Count-only inserts have no result reader. The backend reports affected rows.
template<class Writer>
struct bulk_count_request
{
    table_metadata table;
    std::size_t count;
    operation_callback<Writer> write;
};

// One bounded group per request. The writer binds the entire group and
// the backend delivers every persisted key through read_key.
template<class Writer, class Reader>
struct bulk_insert_request
{
    table_metadata table;
    std::size_t count;
    operation_callback<Writer> write;
    operation_callback<const Reader> read_key;
};

// One callback per requested key, in input order. A null match is a miss.
template<class Reader>
struct lookup_row
{
    const Reader* match;
};

template<class Writer, class Reader>
struct bulk_find_request
{
    table_metadata table;
    operation_callback<Writer> write;
    operation_callback<const lookup_row<Reader>> read;
};

template<class Writer, class Reader>
struct find_request
{
    table_metadata table;
    operation_callback<Writer> write_key;
    operation_callback<const Reader> read;
};

// An optional, synchronous hint from a buffered backend. Never count rows
// just to call this. Like operation_callback, the target is borrowed.
class row_reservation
{
    void* target_ = nullptr;
    void (*reserve_)(void*, std::size_t) = nullptr;

public:
    row_reservation() = default;

    template<class Container> requires requires(Container& c) { c.reserve(std::size_t{}); }
    row_reservation(Container& rows) noexcept
        : target_(std::addressof(rows)), reserve_([](void* target, std::size_t count) {
            static_cast<Container*>(target)->reserve(count);
        }) {}

    void operator()(std::size_t count) const
    {
        if (reserve_)
            reserve_(target_, count);
    }
};

template<class Reader>
struct list_request
{
    table_metadata table;
    operation_callback<const Reader> read;
    row_reservation reserve{};
};

struct mutation_description;

struct insert_description
{
    table_metadata table;
    std::span<const std::size_t> columns;
    std::size_t conflict = std::dynamic_extent;
    bool ignore = false;
    const select_description* source = nullptr;
    std::span<const projection_term> returning{};
    std::span<const std::size_t> conflict_columns{};
    std::span<const relationship_condition> returning_expressions{};
    // Borrowed during dispatch. Source 0 is the stored row, 1 the incoming row.
    const mutation_description* on_conflict = nullptr;
};

// Assignments bind first, in builder order. Predicate slots are local to WHERE.
struct mutation_description
{
    table_metadata table;
    crud_operation kind;
    std::span<const std::size_t> assignments;
    std::span<const expression_node> predicate;
    bool all_rows;
    std::span<const calculation> calculations{};
    std::span<const projection_term> returning{};
    std::span<const relationship_condition> relationships{};
    std::span<const relationship_condition> assignment_expressions{};
    std::span<const relationship_condition> returning_expressions{};
};

template<class Writer>
struct mutation_request
{
    mutation_description query;
    operation_callback<Writer> write;
};

template<class Writer>
struct update_request
{
    table_metadata table;
    operation_callback<Writer> write;
};

template<class Writer>
struct erase_request
{
    table_metadata table;
    operation_callback<Writer> write_key;
};

// Only the returned cursor may survive open_select. Bind during this call.
template<class Writer>
struct open_select_request
{
    select_description query;
    operation_callback<Writer> write;
};

template<class Writer, class Reader>
struct select_request
{
    select_description query;
    operation_callback<Writer> write;
    operation_callback<const Reader> read;
    row_reservation reserve{};
};

// Parent positions are local to a bounded group. The result appends the
// position after the public projection, preserving its column indexes.
struct relationship_request
{
    select_description query;
    std::span<const column_ref> match;
    std::size_t capacity;
};

} // namespace refql

#endif // REFQL_OPERATIONS_H
