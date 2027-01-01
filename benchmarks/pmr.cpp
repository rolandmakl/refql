#include <refql/pmr.hpp>
#include <refql/query.hpp>

#include <algorithm>
#include <array>
#include <functional>
#include <chrono>
#include <fstream>
#include <random>
#include "common/counting_resource.hpp"
#include "driver_query.hpp"
#ifdef DB_sqlite
#include <refql/sqlite/pmr.hpp>
#else
#include <refql/postgres/pmr.hpp>
#endif

namespace {
using timer = std::chrono::steady_clock;
using resource = std::pmr::memory_resource;
constexpr int count = 100000;

struct [[=refql::table{"samples"}]] numbers { int id; int score; };
struct [[=refql::table{"samples"}]] small { int id; std::string tag; };
struct [[=refql::table{"samples"}]] text
{
    int id;
    std::string label;
    std::string address;
    std::optional<std::string> comment;
};
struct [[=refql::table{"samples"}]] binary { int id; std::vector<std::byte> content; };

void fixture(driver::connection& db)
{
#ifdef DB_sqlite
    take(db.execute(R"(CREATE TABLE samples AS
        WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<100000)
        SELECT i AS id, i%17 AS score, 'short' AS tag, printf('%064d',i) AS label,
               printf('%0128d',i) AS address, CASE WHEN i%2=0 THEN printf('%096d',i) END AS comment,
               zeroblob(512) AS content FROM n)"));
#else
    take(db.execute(R"(CREATE TABLE samples AS
        SELECT i AS id, i%17 AS score, 'short'::text AS tag, lpad(i::text,64,'0') AS label,
               lpad(i::text,128,'0') AS address, CASE WHEN i%2=0 THEN lpad(i::text,96,'0') END AS comment,
               decode(repeat('00',512),'hex') AS content FROM generate_series(1,100000) AS i)"));
#endif
}

struct sample
{
    timer::duration build{}, destroy{};
    std::size_t blocks{}, retained{};
    bench::allocation_stats requests{}, upstream{};
};

// Inventory the actual result's live buffers. Capacities exclude allocator
// bookkeeping. Detect short strings by their storage inside the string object.
void inventory(sample& s, const auto& value)
{
    using T = std::remove_cvref_t<decltype(value)>;
    if constexpr (refql::detail::is_optional<T>) {
        if (value) inventory(s, *value);
    } else if constexpr (requires { value.capacity(); }) {
        if (!value.capacity()) return;
        if constexpr (std::same_as<typename T::value_type, char>) {
            std::less<const void*> before;
            if (!before(value.data(), &value) && before(value.data(), &value + 1))
                return;
            ++s.retained; // trailing NUL
        }
        ++s.blocks;
        s.retained += value.capacity() * sizeof(typename T::value_type);
    }
}

template<class T>
void check(sample& s, const auto& rows, const std::vector<T>& input)
{
    if (rows.size() != count)
        throw std::runtime_error("row count mismatch");
    inventory(s, rows);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& a = rows[i];
        const auto& b = input[i];
        if (a.id != int(i + 1))
            throw std::runtime_error("row order mismatch");
        refql::visit_fields(a, [&](auto, const auto& field) { inventory(s, field); });
        if constexpr (std::same_as<T, numbers>) {
            if (a.score != a.id % 17) throw std::runtime_error("numeric mismatch");
        } else if constexpr (std::same_as<T, small>) {
            if (a.tag != "short") throw std::runtime_error("short text mismatch");
        } else if constexpr (std::same_as<T, text>) {
            if (a.label.size() != 64 || a.address.size() != 128 || a.comment.has_value() != (a.id % 2 == 0)
                || std::string_view(a.label) != b.label || std::string_view(a.address) != b.address
                || (a.comment && (a.comment->size() != 96 || std::string_view(*a.comment) != *b.comment)))
                throw std::runtime_error("text mismatch");
        } else {
            if (a.content.size() != 512 || !std::ranges::equal(a.content, b.content))
                throw std::runtime_error("binary mismatch");
        }
    }
}

enum class mode { select, standard, standard_growing, direct, arena, pool, growing, sql_arena, sql_growing, sql_pool };
constexpr std::array names{"select", "standard", "standard_growing", "new_delete",
                           "monotonic", "pool", "monotonic_growing", "select_arena", "select_unreserved", "select_pool"};

template<class T>
sample run(mode kind, driver::connection& db, const auto& query, const std::vector<T>& input, bool instrument)
{
    sample s;
    timer::time_point built, verified;
    bench::counting_resource upstream;
    auto* heap = std::pmr::new_delete_resource();
    auto* base = instrument ? &upstream : heap;
    const auto start = timer::now();
    if (kind == mode::select || kind == mode::standard || kind == mode::standard_growing) {
        std::vector<T> rows;
        if (kind == mode::select) {
            rows = take(refql::execute(db, query));
        } else {
            if (kind == mode::standard)
                rows.reserve(input.size());
            for (const auto& row : input)
                rows.push_back(T(row));
        }
        built = timer::now();
        check(s, rows, input);
        verified = timer::now();
    } else {
        std::optional<std::pmr::monotonic_buffer_resource> arena;
        std::optional<std::pmr::unsynchronized_pool_resource> pool;
        resource* selected = base;
        if (kind == mode::pool || kind == mode::sql_pool)
            selected = &pool.emplace(base);
        else if (kind != mode::direct)
            selected = &arena.emplace(base);
        bench::counting_resource client(*selected);
        auto* destination = instrument ? &client : selected;
        refql::pmr::vector<refql::pmr::record<T>> rows(destination);
        if (kind >= mode::sql_arena) {
            const auto hint = kind == mode::sql_growing ? 0 : input.size();
            rows = take(refql::execute(db, query, refql::pmr::memory_resource{*destination, hint}));
        } else {
            if (kind != mode::growing)
                rows.reserve(input.size());
            for (const auto& row : input)
                rows.push_back(refql::pmr::materialize(row, *destination));
        }
        built = timer::now();
        check(s, rows, input);
        s.requests = client.stats();
        if (instrument && s.retained != s.requests.live)
            throw std::runtime_error("unexpected allocation outside the supplied resource");
        verified = timer::now();
    }
    s.destroy = timer::now() - verified;
    s.build = built - start;
    s.upstream = upstream.stats();
    if (s.upstream.live || s.upstream.allocations != s.upstream.deallocations)
        throw std::runtime_error("unbalanced upstream allocations");
    return s;
}

template<class T>
void measure(driver::connection& db, std::ostream& out, const char* shape)
{
    auto query = refql::select<T>().order_by(refql::field<^^T::id>.ascending());
    auto input = take(refql::execute(db, query));
    std::array<sample, names.size()> counts;
    std::array cases{mode::select, mode::standard, mode::standard_growing, mode::direct,
                     mode::arena, mode::pool, mode::growing, mode::sql_arena, mode::sql_growing, mode::sql_pool};
    for (auto kind : cases)
        counts[static_cast<int>(kind)] = run(kind, db, query, input, true);
    std::mt19937 order(18);
    for (int repeat = 1; repeat <= 9; ++repeat) {
        std::shuffle(cases.begin(), cases.end(), order);
        for (auto kind : cases) {
            const auto i = static_cast<int>(kind);
            auto timing = run(kind, db, query, input, false);
            const auto& memory = counts[i];
            if (memory.blocks != timing.blocks || memory.retained != timing.retained)
                throw std::runtime_error("inconsistent result storage between passes");
            using ns = std::chrono::nanoseconds;
            out << shape << ',' << names[i] << ',' << repeat << ','
                << std::chrono::duration_cast<ns>(timing.build).count() << ','
                << std::chrono::duration_cast<ns>(timing.destroy).count() << ','
                << memory.blocks << ',' << memory.retained << ',';
            if (kind == mode::standard || kind == mode::standard_growing || kind == mode::select)
                out << ",,,,";
            else
                out << memory.requests.allocations << ',' << memory.requests.bytes << ','
                    << memory.upstream.allocations << ',' << memory.upstream.bytes << ',' << memory.upstream.peak;
            out << '\n';
        }
    }
    std::cout << shape << " verified\n";
}
} // namespace

int main(int argc, char** argv)
try {
    if (argc != 2)
        return 2;
    std::ofstream out(argv[1]);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out << "shape,case,repeat,build_ns,destroy_ns,live_blocks,retained_bytes,requests,requested_bytes,"
           "upstream_allocations,upstream_bytes,peak_upstream_bytes\n";
#ifdef DB_sqlite
    auto db = take(driver::connection::open(":memory:"));
#else
    const auto* info = std::getenv("REFQL_BENCH_POSTGRES");
    if (!info || !*info)
        throw std::runtime_error("set REFQL_BENCH_POSTGRES");
    auto db = take(driver::connection::open(info));
#endif
    auto tx = take(db.begin_transaction());
    fixture(db);
    measure<numbers>(db, out, "numeric");
    measure<small>(db, out, "short");
    measure<text>(db, out, "text");
    measure<binary>(db, out, "blob");
    take(tx.rollback());
    out.close();
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
