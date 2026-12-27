#include "memory.hpp"

namespace memory {

refql::result<void> bind_value(writer& out, int index, const std::string& value)
{
    if (index != 1)
        return refql::unexpected(refql::error{1, 1, "unexpected field", "bind"});
    out.text = value;
    return {};
}

refql::result<void> execute_insert(connection& db, refql::insert_request<writer, reader> request)
{
    const auto& table = request.table;
    if (table.name != "notes" || table.columns.size() != 2 || table.key_index != 0
        || !table.columns.front().generated || table.columns.back().name != "body")
        return refql::unexpected(refql::error{1, 1, "unexpected metadata", "insert"});
    writer out;
    if (auto result = request.write(out); !result)
        return result;
    db.values.push_back(std::move(out.text));
    return request.read_key({static_cast<std::int64_t>(db.values.size()), db.values.back()});
}

refql::result<void> execute_list(connection& db, refql::list_request<reader> request)
{
    std::int64_t key = 0;
    for (const auto& text : db.values)
        if (auto result = request.read({++key, text}); !result)
            return result;
    return {};
}

} // namespace memory
