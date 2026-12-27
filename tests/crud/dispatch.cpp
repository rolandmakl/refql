// Include the generic definitions before declaring any backend operations.
#include <refql/crud.hpp>
#include <refql/record_decoder.hpp>
#include "memory.hpp"

#include <optional>

namespace memory {

template<class T>
refql::table_metadata describe_table(connection&, std::type_identity<T>)
{
    return refql::entity_descriptor<T>::metadata;
}

template<class T>
refql::result<T> read_value(const reader& in, int column)
{
    if (column != 0)
        return refql::unexpected(refql::error{1, 1, "unexpected column", "read"});
    return in.key;
}

template<class T>
refql::result<T> read_record(const reader& in)
{
    return T{in.key, in.text};
}

// This backend delivers supplied keys in reverse order. No SQL or native
// column layout is involved.
struct bulk
{
    enum response { reverse, wrong, extra, missing } mode = reverse;
};

struct sink { std::vector<std::int64_t> keys; };

template<class T>
refql::table_metadata describe_table(bulk&, std::type_identity<T>)
{
    return refql::entity_descriptor<T>::metadata;
}

std::size_t bulk_insert_limit(bulk&, refql::table_metadata) { return 3; }
refql::result<bulk> prepare_bulk_insert(bulk& db, refql::table_metadata, std::size_t) { return db; }

refql::result<void> bind_value(sink& out, int index, std::int64_t key)
{
    if (index != int(out.keys.size()) + 1)
        return refql::unexpected(refql::error{1, 1, "unexpected position", "bind"});
    out.keys.push_back(key);
    return {};
}

refql::result<void> execute_bulk_insert(bulk& db, refql::bulk_insert_request<sink, reader> request)
{
    sink out;
    if (auto result = request.write(out); !result)
        return result;
    if (out.keys.size() != request.count)
        return refql::unexpected(refql::error{1, 1, "unexpected count", "insert"});
    if (db.mode == bulk::wrong)
        out.keys.front() = -1;
    if (db.mode == bulk::extra)
        out.keys.push_back(-1);
    if (db.mode == bulk::missing)
        out.keys.pop_back();
    for (auto key : std::views::reverse(out.keys))
        if (auto status = request.read_key({key, ""}); !status)
            return status;
    return {};
}

std::size_t bulk_insert_limit(bulk&, refql::table_metadata, refql::bulk_output) { return 3; }

refql::result<bulk> prepare_bulk_insert(bulk& db, refql::table_metadata, std::size_t count,
                                        refql::bulk_output output)
{
    if (count != 3 || output != refql::bulk_output::count)
        return refql::unexpected(refql::error{1, 1, "unexpected group", "prepare"});
    return db;
}

refql::result<std::int64_t> execute_bulk_insert_without_keys(bulk&, refql::bulk_count_request<sink> request)
{
    sink out;
    if (auto result = request.write(out); !result)
        return refql::unexpected(std::move(result.error()));
    // Ignore even keys to exercise accumulation of actual affected counts.
    return std::ranges::count_if(out.keys, [](auto key) { return key % 2; });
}

// Only this backend supplies an automatic preference. Observe the actual
// statement shapes selected by the common layer without executing SQL.
struct sized_bulk : bulk
{
    std::vector<std::size_t> shapes;
    int preferences = 0;
};

std::size_t preferred_bulk_insert_size(sized_bulk& db, refql::table_metadata, refql::bulk_output output)
{
    ++db.preferences;
    return output == refql::bulk_output::keys ? 2 : 4;
}

std::size_t bulk_insert_limit(sized_bulk&, refql::table_metadata) { return 1000; }
std::size_t bulk_insert_limit(sized_bulk&, refql::table_metadata, refql::bulk_output) { return 1000; }

refql::result<bulk> prepare_bulk_insert(sized_bulk& db, refql::table_metadata, std::size_t n,
                                        refql::bulk_output = refql::bulk_output::keys)
{
    db.shapes.push_back(n);
    return bulk{};
}

using refql::operator|;

struct stream_rows { using policy_category = stream_rows; };
struct stream_handle { connection& db; };

refql::result<stream_handle> prepare_streamed_insert(connection& db, refql::table_metadata,
                                                     refql::policy_set<stream_rows, refql::without_keys_t>)
{
    return stream_handle{db};
}

refql::result<std::int64_t> execute_streamed_insert(stream_handle& handle,
                                                    refql::streamed_insert_request<writer> request)
{
    for (std::size_t i = 0; i < request.count; ++i) {
        writer out;
        refql::indexed_input<writer> slot{i, out};
        if (auto status = request.write(slot); !status)
            return refql::unexpected(std::move(status.error()));
        handle.db.values.push_back(std::move(out.text));
    }
    return request.count;
}

refql::change_limits bulk_change_limits(bulk&, refql::table_metadata, refql::crud_operation)
{
    return {3, 2};
}

struct key_handle { std::size_t count; };

refql::result<key_handle> prepare_bulk_change(bulk&, refql::table_metadata, refql::crud_operation,
                                                std::size_t count)
{
    return key_handle{count};
}

refql::result<void> execute_bulk_find(key_handle& plan, refql::bulk_find_request<sink, reader> request)
{
    sink out;
    if (auto status = request.write(out); !status)
        return status;
    if (plan.count != out.keys.size())
        return refql::unexpected(refql::error{1, 1, "wrong shape", "find"});
    for (auto key : out.keys) {
        const reader row{key, "body"};
        if (auto status = request.read({key % 2 ? &row : nullptr}); !status)
            return status;
    }
    return {};
}

refql::result<std::int64_t> execute_erase(key_handle& plan, refql::erase_request<sink> request)
{
    sink out;
    if (auto status = request.write_key(out); !status)
        return refql::unexpected(std::move(status.error()));
    if (plan.count != out.keys.size())
        return refql::unexpected(refql::error{1, 1, "wrong shape", "erase"});
    return std::ranges::count_if(out.keys, [](auto key) { return key % 2; });
}

struct ordered { using policy_category = ordered; };
struct max_length
{
    using policy_category = max_length;
    std::size_t value;
};

struct prepared_notes
{
    connection& db;
    std::optional<std::size_t> limit = std::nullopt;
};

refql::result<prepared_notes> prepare_ordered_insert(connection& db, refql::table_metadata,
                                                     ordered, refql::ordered_use)
{
    return prepared_notes{db};
}

// Both operand orders resolve to one concrete operation. Reject extra options.
template<class... P>
    requires (sizeof...(P) == 2) && refql::policy_set<P...>::template contains<ordered>
          && refql::policy_set<P...>::template contains<max_length>
refql::result<prepared_notes> prepare_ordered_insert(connection& db, refql::table_metadata,
                                                     const refql::policy_set<P...>& options, refql::ordered_use)
{
    auto limit = options.template get<max_length>().value;
    if (!limit)
        return refql::unexpected(refql::error{1, 1, "invalid length", "prepare"});
    return prepared_notes{db, limit};
}

refql::result<void> execute_ordered_insert(prepared_notes& plan, refql::ordered_insert_request<writer, reader> request)
{
    for (std::size_t i = 0; i < request.count; ++i) {
        writer out;
        refql::indexed_input<writer> slot{i, out};
        if (auto written = request.write(slot); !written)
            return written;
        if (plan.limit && out.text.size() > *plan.limit)
            return refql::unexpected(refql::error{1, 1, "text too long", "insert"});
        plan.db.values.push_back(std::move(out.text));
        if (auto read = request.read_key({std::int64_t(plan.db.values.size()), plan.db.values.back()}); !read)
            return read;
    }
    return {};
}

} // namespace memory

struct [[=refql::table{"notes"}]] note
{
    [[=refql::primary_key{.generated = true}]] std::int64_t id;
    [[=refql::column{"body"}]] std::string text;
};

struct supplied
{
    [[=refql::primary_key{}]] std::int64_t key;
};

struct unrelated { using policy_category = unrelated; };

template<class Options>
concept accepts_options = requires(memory::connection& db, const std::vector<note>& rows, Options options) {
    refql::insert_many(db, rows, options);
    refql::prepare_insert_many<note>(db, rows.size(), options);
};

using options = decltype(memory::ordered{} | memory::max_length{3});
static_assert(accepts_options<options>);
static_assert(!accepts_options<memory::max_length>);
static_assert(!accepts_options<decltype(memory::ordered{} | memory::max_length{3} | unrelated{})>);

bool composed_policies()
{
    memory::connection db;
    const note messages[] = {{0, "one"}, {0, "two"}};
    auto limit = memory::max_length{messages[0].text.size()};
    auto settings = memory::ordered{} | limit;
    limit.value = 2;
    auto plan = refql::prepare_insert_many<note>(db, 2, settings).value();
    settings = memory::ordered{} | limit;
    if (refql::insert_many(db, messages, settings) || !db.values.empty())
        return false;
    if (plan.execute(messages).value() != std::vector<std::int64_t>{1, 2})
        return false;
    auto reversed = memory::max_length{3} | memory::ordered{};
    if (refql::insert_many(db, messages, reversed).value() != std::vector<std::int64_t>{3, 4})
        return false;
    auto invalid = memory::ordered{} | memory::max_length{0};
    return !refql::prepare_insert_many<note>(db, 2, invalid)
        && !refql::insert_many(db, messages, invalid) && db.values.size() == 4;
}

bool group_shapes()
{
    using refql::batch_size;
    using refql::without_keys;
    memory::sized_bulk db;
    auto verify = [&](std::size_t width, auto... policy) {
        db.shapes.clear();
        auto plan = refql::prepare_insert_many<supplied>(db, 1025, policy...);
        return plan && db.shapes == std::vector<std::size_t>{width, 1025 % width};
    };
    return verify(128) && verify(128, without_keys)
        && verify(512, batch_size{1024}) && verify(1000, without_keys | batch_size{1024})
        && db.preferences == 0 && verify(2, batch_size{}) && verify(4, batch_size{} | without_keys)
        && db.preferences == 2;
}

int main()
{
    if (!group_shapes())
        return 8;
    if (!composed_policies())
        return 7;
    memory::connection notes;
    const note messages[] = {{0, "one"}, {0, "two"}};
    auto keys = refql::insert_many(notes, messages, memory::ordered{});
    if (keys.value() != std::vector<std::int64_t>{1, 2} || notes.values.back() != "two")
        return 6;
    if (refql::insert_many(notes, messages, memory::stream_rows{} | refql::without_keys).value() != 2
        || notes.values.size() != 4)
        return 11;
    memory::bulk backend;
    const std::int64_t ids[] = {7, 4, 3, 5, 6};
    if (refql::erase_many<supplied>(backend, ids, refql::batch_size{}).value() != 3)
        return 12;
    auto found = refql::find_many<note>(backend, ids, refql::batch_size{}).value();
    if (found.size() != 5 || found[0]->id != 7 || found[1] || found[3]->id != 5 || found[4])
        return 13;
    const supplied inputs[] = {{9}, {3}, {7}, {4}, {8}, {1}, {6}};
    if (refql::insert_many(backend, inputs).value() != std::vector<std::int64_t>{9, 3, 7, 4, 8, 1, 6})
        return 2;
    if (refql::insert_many(backend, inputs, refql::without_keys).value() != 4)
        return 5;
    if (refql::insert_many(backend, inputs, refql::batch_size{}).value()
        != std::vector<std::int64_t>{9, 3, 7, 4, 8, 1, 6})
        return 9;
    if (refql::insert_many(backend, inputs, refql::without_keys | refql::batch_size{}).value() != 4)
        return 10;
    for (auto mode : {memory::bulk::wrong, memory::bulk::extra, memory::bulk::missing}) {
        backend.mode = mode;
        if (refql::insert_many(backend, inputs))
            return 3;
    }
    refql::record_decoder<note> decoder;
    if (decoder.decode(memory::reader{3, "raw"}).value().text != "raw")
        return 4;
    memory::connection db;
    if (refql::insert(db, note{42, "hello"}).value() != 1)
        return 1;
    auto rows = refql::list<note>(db).value();
    return rows.size() == 1 && rows[0].id == 1 && rows[0].text == "hello" ? 0 : 1;
}
