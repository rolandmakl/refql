// Include the generic definitions before declaring any backend operations.
#include <refql/crud.hpp>
#include <refql/record_decoder.hpp>
#include "memory.hpp"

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
        return std::unexpected(refql::error{1, 1, "unexpected column", "read"});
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
        return std::unexpected(refql::error{1, 1, "unexpected position", "bind"});
    out.keys.push_back(key);
    return {};
}

refql::result<void> execute_bulk_insert(bulk& db, refql::bulk_insert_request<sink, reader> request)
{
    sink out;
    if (auto result = request.write(out); !result)
        return result;
    if (out.keys.size() != request.count)
        return std::unexpected(refql::error{1, 1, "unexpected count", "insert"});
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
        return std::unexpected(refql::error{1, 1, "unexpected group", "prepare"});
    return db;
}

refql::result<std::int64_t> execute_bulk_insert_without_keys(bulk&, refql::bulk_count_request<sink> request)
{
    sink out;
    if (auto result = request.write(out); !result)
        return std::unexpected(std::move(result.error()));
    // Ignore even keys to exercise accumulation of actual affected counts.
    return std::ranges::count_if(out.keys, [](auto key) { return key % 2; });
}

struct ordered {};
struct prepared_notes { connection& db; };

refql::result<prepared_notes> prepare_ordered_insert(connection& db, refql::table_metadata,
                                                     ordered, refql::ordered_use)
{
    return prepared_notes{db};
}

refql::result<void> execute_ordered_insert(prepared_notes& plan, refql::ordered_insert_request<writer, reader> request)
{
    for (std::size_t i = 0; i < request.count; ++i) {
        writer out;
        refql::indexed_input<writer> slot{i, out};
        if (auto written = request.write(slot); !written)
            return written;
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

int main()
{
    memory::connection notes;
    const note messages[] = {{0, "one"}, {0, "two"}};
    auto keys = refql::insert_many(notes, messages, memory::ordered{});
    if (keys.value() != std::vector<std::int64_t>{1, 2} || notes.values.back() != "two")
        return 6;
    memory::bulk backend;
    const supplied inputs[] = {{9}, {3}, {7}, {4}, {8}, {1}, {6}};
    if (refql::insert_many(backend, inputs).value() != std::vector<std::int64_t>{9, 3, 7, 4, 8, 1, 6})
        return 2;
    if (refql::insert_many_without_keys(backend, inputs).value() != 4)
        return 5;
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
