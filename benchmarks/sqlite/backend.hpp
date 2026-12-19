#pragma once

#include <refql/sqlite.hpp>
#include <sqlite3.h>
#include <cstdio>
#include <unistd.h>

namespace bench {

using db_type = refql::sqlite::connection;
constexpr auto schema = "main.";
constexpr auto p1 = "?";
constexpr auto p2 = "?";

struct database
{
    std::string path;
    db_type db;

    explicit database(std::string_view storage)
        : path(storage == "memory" ? ":memory:" : temporary()), db(take(db_type::open(path)))
    {
        benchmark::AddCustomContext("sqlite", sqlite3_libversion());
        for (auto pragma : {"journal_mode", "synchronous"}) {
            auto stmt = take(db.prepare(std::string("PRAGMA ") + pragma));
            auto row = take(stmt.step());
            check(row.has_value());
            benchmark::AddCustomContext(pragma, reinterpret_cast<const char*>(sqlite3_column_text(stmt.handle(), 0)));
        }
    }

    static std::string temporary()
    {
        char file[] = "/tmp/refql-bench-XXXXXX";
        int fd = mkstemp(file);
        if (fd < 0)
            throw std::runtime_error("mkstemp failed");
        close(fd);
        return file;
    }

    ~database()
    {
        (void)db.close();
        if (path != ":memory:")
            std::remove(path.c_str());
    }
};

struct native_row
{
    sqlite3_stmt* stmt;
    void layout(std::vector<entry>&) const
    {
        check(sqlite3_column_count(stmt) == 3);
        int i = 0;
        for (std::string_view expected : {"id", "team", "label"}) {
            auto* name = sqlite3_column_name(stmt, i++);
            check(name && expected == name);
        }
    }

    entry checked_entry() const
    {
        auto number = [&](int index) {
            check(sqlite3_column_type(stmt, index) == SQLITE_INTEGER);
            auto value = sqlite3_column_int64(stmt, index);
            check(std::in_range<int>(value));
            return static_cast<int>(value);
        };
        check(sqlite3_column_type(stmt, 2) == SQLITE_TEXT);
        return {number(0), number(1), text(2)};
    }

    int integer(int i) const { return sqlite3_column_int(stmt, i); }
    std::int64_t key() const { return sqlite3_column_int64(stmt, 0); }
    std::string text(int i) const
    {
        auto data = sqlite3_column_text(stmt, i);
        check(data != nullptr);
        return {reinterpret_cast<const char*>(data), std::size_t(sqlite3_column_bytes(stmt, i))};
    }
};

class native_command
{
    sqlite3* db;
    std::string sql;
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> stmt{nullptr, sqlite3_finalize};
    bool reuse;

    void prepare()
    {
        sqlite3_stmt* raw = nullptr;
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &raw, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(db));
        stmt.reset(raw);
    }

public:
    native_command(db_type& connection, std::string sql, bool reuse)
        : db(connection.handle()), sql(std::move(sql)), reuse(reuse)
    {
        if (reuse)
            prepare();
    }

    void execute(parameters args, auto read)
    {
        if (!reuse)
            prepare();
        auto* raw = stmt.get();
        if (args.text)
            check(sqlite3_bind_text(raw, 1, args.text->data(), int(args.text->size()), SQLITE_TRANSIENT) == SQLITE_OK);
        if (args.has_number)
            check(sqlite3_bind_int(raw, args.text ? 2 : 1, args.number) == SQLITE_OK);
        int status;
        while ((status = sqlite3_step(raw)) == SQLITE_ROW)
            read(native_row{raw});
        if (status != SQLITE_DONE)
            throw std::runtime_error(sqlite3_errmsg(db));
        if (!sqlite3_column_count(raw))
            check(sqlite3_changes64(db) == 1);
        if (reuse)
            check(sqlite3_reset(raw) == SQLITE_OK);
        else
            stmt.reset();
    }
};

class driver_command
{
    db_type& db;
    std::string sql;
    std::optional<refql::sqlite::statement> stmt;

public:
    driver_command(db_type& db, std::string sql, bool reuse) : db(db), sql(std::move(sql))
    {
        if (reuse)
            stmt.emplace(take(db.prepare(this->sql)));
    }

    void execute(auto write, auto read)
    {
        auto reuse = stmt.has_value();
        if (!reuse)
            stmt.emplace(take(db.prepare(sql)));
        write(*stmt);
        while (auto row = take(stmt->step()))
            read(*row);
        if (!sqlite3_column_count(stmt->handle()))
            check(sqlite3_changes64(db.handle()) == 1);
        if (reuse)
            take(stmt->reset());
        else
            stmt.reset();
    }
};

} // namespace bench
