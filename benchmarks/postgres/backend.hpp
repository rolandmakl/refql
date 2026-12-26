#ifndef REFQL_POSTGRES_BENCHMARK_BACKEND_H
#define REFQL_POSTGRES_BENCHMARK_BACKEND_H

#include <refql/postgres.hpp>
#include <libpq-fe.h>

namespace bench {

using db_type = refql::postgres::connection;
constexpr auto schema = "public.";
constexpr auto p1 = "$1";
constexpr auto p2 = "$2";

struct database
{
    db_type db;

    static db_type open()
    {
        auto info = std::getenv("REFQL_BENCH_POSTGRES");
        if (!info || !*info)
            throw std::runtime_error("set REFQL_BENCH_POSTGRES to a disposable database");
        return take(db_type::open(info));
    }

    explicit database(std::string_view) : db(open())
    {
        benchmark::AddCustomContext("libpq", std::to_string(PQlibVersion()));
        benchmark::AddCustomContext("server", std::to_string(PQserverVersion(db.handle())));
    }
};

struct native_row
{
    PGresult* result;
    int row;

    template<class T>
    T number(int column) const
    {
        T value;
        check(PQgetlength(result, row, column) == sizeof(value));
        std::memcpy(&value, PQgetvalue(result, row, column), sizeof(value));
        if constexpr (std::endian::native == std::endian::little)
            value = std::byteswap(value);
        return value;
    }

    void layout(std::vector<entry>& rows) const
    {
        check(PQnfields(result) == 3);
        int i = 0;
        for (std::string_view expected : {"id", "team", "label"}) {
            auto* name = PQfname(result, i++);
            check(name && expected == name);
        }
        rows.reserve(PQntuples(result));
    }

    entry checked_entry() const
    {
        for (int i = 0; i < 3; ++i) {
            check(PQfformat(result, i) == 1 && PQftype(result, i) == (i == 2 ? 25u : 23u));
            check(!PQgetisnull(result, row, i));
        }
        return {integer(0), integer(1), text(2)};
    }

    int integer(int i) const { return number<std::int32_t>(i); }
    std::int64_t key() const { return number<std::int64_t>(0); }
    std::string text(int i) const
    {
        return {PQgetvalue(result, row, i), std::size_t(PQgetlength(result, row, i))};
    }
};

class native_command
{
    PGconn* db;
    std::string sql;
    bool reuse;

    auto checked(PGresult* raw, ExecStatusType expected)
    {
        std::unique_ptr<PGresult, decltype(&PQclear)> result(raw, PQclear);
        if (!result || PQresultStatus(raw) != expected)
            throw std::runtime_error(PQerrorMessage(db));
        return result;
    }

public:
    native_command(db_type& connection, std::string sql, bool reuse)
        : db(connection.handle()), sql(std::move(sql)), reuse(reuse)
    {
        if (reuse)
            checked(PQprepare(db, "bench", this->sql.c_str(), 0, nullptr), PGRES_COMMAND_OK);
    }
    REFQL_COPY_PROTECTOR(native_command);
    ~native_command()
    {
        if (reuse)
            PQclear(PQclosePrepared(db, "bench"));
    }

    void execute(parameters args, auto read)
    {
        int value = args.number;
        if constexpr (std::endian::native == std::endian::little)
            value = std::byteswap(value);
        const auto* bytes = reinterpret_cast<const char*>(&value);
        const char* values[] = {args.text ? args.text->data() : bytes, bytes};
        int lengths[] = {args.text ? int(args.text->size()) : 4, 4};
        int formats[] = {1, 1};
        Oid types[] = {args.text ? 25u : 23u, 23u};
        int count = int(args.text != nullptr) + args.has_number;
        auto raw = reuse ? PQexecPrepared(db, "bench", count, values, lengths, formats, 1)
                         : PQexecParams(db, sql.c_str(), count, types, values, lengths, formats, 1);
        if (raw && PQresultStatus(raw) == PGRES_COMMAND_OK) {
            auto result = checked(raw, PGRES_COMMAND_OK);
            check(std::string_view(PQcmdTuples(raw)) == "1");
            return;
        }
        auto rows = checked(raw, PGRES_TUPLES_OK);
        for (int i = 0; i < PQntuples(raw); ++i)
            read(native_row{raw, i});
    }
};

class driver_command
{
    db_type& db;
    std::string sql;
    std::optional<refql::postgres::prepared_statement> stmt;

public:
    driver_command(db_type& db, std::string sql, bool reuse) : db(db), sql(std::move(sql))
    {
        if (reuse)
            stmt.emplace(take(db.prepare(this->sql)));
    }

    void execute(auto write, auto read)
    {
        refql::postgres::parameter_list params;
        write(params);
        auto rows = take(stmt ? stmt->execute(params) : db.execute(sql, params));
        if (!rows.column_count())
            check(take(rows.affected_rows()) == 1);
        for (int i = 0; i < rows.row_count(); ++i)
            read(take(rows.row(i)));
    }
};

} // namespace bench

#endif // REFQL_POSTGRES_BENCHMARK_BACKEND_H
