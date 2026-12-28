#include <refql/sqlite/functions.hpp>
#include "session.hpp"

#include <cmath>

namespace refql::sqlite {
namespace {

int flags(function_options options)
{
    return SQLITE_UTF8 | (options.deterministic ? SQLITE_DETERMINISTIC : 0)
                       | (options.direct_only ? SQLITE_DIRECTONLY : 0);
}

bool valid_function(std::string_view name, function_options options)
{
    return detail::valid_name(name) && name.size() <= 255 && options.arity >= -1
        && (name.size() < 6 || sqlite3_strnicmp(name.data(), "refql_", 6) != 0);
}

std::vector<sql_value> arguments(int count, sqlite3_value** values)
{
    std::vector<sql_value> args;
    args.reserve(count);
    for (int i = 0; i < count; ++i) {
        auto arg = values[i];
        switch (sqlite3_value_type(arg)) {
        case SQLITE_NULL: args.emplace_back(std::monostate{}); break;
        case SQLITE_INTEGER: args.emplace_back(static_cast<std::int64_t>(sqlite3_value_int64(arg))); break;
        case SQLITE_FLOAT: args.emplace_back(sqlite3_value_double(arg)); break;
        case SQLITE_TEXT: {
            auto text = reinterpret_cast<const char*>(sqlite3_value_text(arg));
            if (!text)
                throw std::bad_alloc();
            args.emplace_back(std::string(text, sqlite3_value_bytes(arg)));
            break;
        }
        case SQLITE_BLOB: {
            auto bytes = static_cast<const std::byte*>(sqlite3_value_blob(arg));
            int size = sqlite3_value_bytes(arg);
            if (!bytes && size)
                throw std::bad_alloc();
            args.emplace_back(size ? std::vector<std::byte>(bytes, bytes + size) : std::vector<std::byte>{});
            break;
        }
        }
    }
    return args;
}

void emit(sqlite3_context* ctx, const result<sql_value>& output)
{
    if (!output) {
        sqlite3_result_error(ctx, output.error().message.c_str(), -1);
        return;
    }
    std::visit([ctx](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::same_as<T, std::monostate>)
            sqlite3_result_null(ctx);
        else if constexpr (std::same_as<T, std::int64_t>)
            sqlite3_result_int64(ctx, value);
        else if constexpr (std::same_as<T, double>) {
            if (std::isfinite(value))
                sqlite3_result_double(ctx, value);
            else
                sqlite3_result_error(ctx, "non-finite function result", -1);
        } else if constexpr (std::same_as<T, std::string>)
            sqlite3_result_text64(ctx, value.data(), value.size(), SQLITE_TRANSIENT, SQLITE_UTF8);
        else if (value.empty())
            sqlite3_result_zeroblob(ctx, 0);
        else
            sqlite3_result_blob64(ctx, value.data(), value.size(), SQLITE_TRANSIENT);
    }, *output);
}

// Neither allocation failures nor exceptions from application callbacks may
// unwind through the SQLite C stack.
void invoke_checked(sqlite3_context* ctx, auto run) noexcept
{
    try {
        run();
    } catch (const std::bad_alloc&) {
        sqlite3_result_error_nomem(ctx);
    } catch (...) {
        sqlite3_result_error(ctx, "C++ function callback failed", -1);
    }
}

void scalar(sqlite3_context* ctx, int n, sqlite3_value** values) noexcept
{
    invoke_checked(ctx, [&] {
        auto& fn = *static_cast<scalar_function*>(sqlite3_user_data(ctx));
        emit(ctx, fn(arguments(n, values)));
    });
}

using callbacks = detail::aggregate_callbacks;

// SQLite zero-initializes one pointer per aggregate group. xFinal releases
// the object even after a failed xStep, and handles empty groups too.
struct group
{
    std::shared_ptr<void> data;
    bool failed = false;
};

void with_group(sqlite3_context* ctx, bool final, auto run) noexcept
{
    invoke_checked(ctx, [&] {
        auto& fn = *static_cast<callbacks*>(sqlite3_user_data(ctx));
        auto slot = static_cast<group**>(sqlite3_aggregate_context(ctx, sizeof(group*)));
        if (!slot)
            throw std::bad_alloc();
        if (!*slot)
            *slot = new group{fn.make()};
        auto& current = **slot;
        std::unique_ptr<group> cleanup(final ? std::exchange(*slot, nullptr) : nullptr);
        if (!current.failed) {
            current.failed = true;
            current.failed = !run(fn, current.data.get());
        }
    });
}

template<bool Inverse>
void update(sqlite3_context* ctx, int n, sqlite3_value** values) noexcept
{
    with_group(ctx, false, [&](callbacks& fn, void* state) {
        auto status = (Inverse ? fn.inverse : fn.step)(state, arguments(n, values));
        if (!status)
            sqlite3_result_error(ctx, status.error().message.c_str(), -1);
        return status.has_value();
    });
}

template<bool Final>
void output(sqlite3_context* ctx) noexcept
{
    with_group(ctx, Final, [&](callbacks& fn, void* state) {
        auto value = fn.value(state);
        emit(ctx, value);
        return value.has_value();
    });
}

using comparator = std::function<int(std::string_view, std::string_view)>;

int compare(void* ptr, int n, const void* a, int m, const void* b) noexcept
{
    auto& fn = *static_cast<comparator*>(ptr);
    return fn({static_cast<const char*>(a), static_cast<std::size_t>(n)},
              {static_cast<const char*>(b), static_cast<std::size_t>(m)});
}

template<class T>
void destroy(void* ptr) noexcept { delete static_cast<T*>(ptr); }

} // namespace

result<void> create_function(connection& db, std::string_view name, scalar_function fn, function_options options)
{
    auto raw = detail::session::get(db, "create_function");
    if (!raw)
        return refql::unexpected(raw.error());
    if (!valid_function(name, options) || !fn)
        return detail::failure(SQLITE_MISUSE, "create_function", "invalid function or reserved name");
    std::string key(name);
    int rc = sqlite3_create_function_v2(*raw, key.c_str(), options.arity, flags(options),
        new scalar_function(std::move(fn)), scalar, nullptr, nullptr, destroy<scalar_function>);
    if (rc == SQLITE_OK)
        detail::session::state(db)->persistent_callbacks = true;
    return detail::check(*raw, rc, "create_function");
}

result<void> detail::register_aggregate(connection& db, std::string_view name, callbacks fn, function_options options)
{
    auto raw = session::get(db, "create_aggregate");
    if (!raw)
        return refql::unexpected(raw.error());
    if (!valid_function(name, options))
        return failure(SQLITE_MISUSE, "create_aggregate", "invalid function or reserved name");
    std::string key(name);
    bool window = static_cast<bool>(fn.inverse);
    int rc = sqlite3_create_window_function(*raw, key.c_str(), options.arity, flags(options),
        new callbacks(std::move(fn)), update<false>, output<true>, window ? output<false> : nullptr,
        window ? update<true> : nullptr, destroy<callbacks>);
    if (rc == SQLITE_OK)
        detail::session::state(db)->persistent_callbacks = true;
    return check(*raw, rc, "create_aggregate");
}

result<void> detail::register_collation(connection& db, std::string_view name, comparator fn)
{
    auto raw = session::get(db, "create_collation");
    if (!raw)
        return refql::unexpected(raw.error());
    if (!valid_name(name) || !fn)
        return failure(SQLITE_MISUSE, "create_collation", "invalid collation");
    auto owner = std::make_unique<comparator>(std::move(fn));
    // Unlike create_function_v2, failed collation registration retains ownership here.
    int rc = sqlite3_create_collation_v2(*raw, std::string(name).c_str(), SQLITE_UTF8, owner.get(),
                                         compare, destroy<comparator>);
    if (rc == SQLITE_OK) {
        owner.release();
        session::state(db)->persistent_callbacks = true;
    }
    return check(*raw, rc, "create_collation");
}

} // namespace refql::sqlite
