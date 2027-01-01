// The backend declarations come after the generic execute template.
#include <refql/query.hpp>
#include "range.hpp"

namespace numbers {

template<class T>
refql::table_metadata describe_table(connection&, std::type_identity<T>)
{
    return refql::entity_descriptor<T>::metadata;
}

template<class T>
refql::result<T> read_record(const reader& in)
{
    return T{in.value};
}

template<class T> requires std::same_as<T, std::int64_t>
refql::result<T> read_value(const reader& in, int column)
{
    if (column != 0)
        return refql::unexpected(refql::error{1, 1, "unknown column", "read"});
    return in.value;
}

} // namespace numbers

struct sample
{
    [[=refql::column{"number"}, =refql::primary_key{}]] std::int64_t value;
};

struct [[=refql::table{"link"}]] sample_link
{
    [[=refql::foreign_key{^^sample::value}]] std::int64_t number;
};

struct partial
{
    [[=refql::default_value{3}]] std::int64_t quantity;
    std::int64_t price;
    [[=refql::generated_column{refql::field<^^partial::quantity> * refql::field<^^partial::price>}]] std::int64_t total;
};

struct summary { std::int64_t number; };

template<class P, class Q>
concept has_stream = requires(P& p, Q q) { p.stream(q); };

int main()
{
    numbers::connection target{{2, 4, 6}};
    struct counter { [[=refql::primary_key{}]] std::int64_t id; std::int64_t amount; };
    auto amount = refql::field<^^counter::amount>;
    auto merge = refql::upsert(counter{4, 8}).set(amount, amount + refql::excluded(amount))
        .where(refql::excluded(amount) > 3);
    if (refql::execute(target, merge).value() != 1 || refql::execute(target, merge.dynamic()).value() != 1)
        return 4;
    auto partial_write = refql::insert<partial>().set(refql::field<^^partial::price>, 7);
    auto runtime_write = refql::dynamic_insert<partial>();
    if (!runtime_write.set("price", 7) || refql::execute(target, partial_write).value() != 1 ||
        refql::execute(target, runtime_write).value() != 1)
        return 5;
    auto assigned = refql::field<^^summary::number>;
    auto change = refql::update<summary>().where(assigned > 3).set(assigned, 8);
    if (refql::execute(target, change.dynamic()).value() != 2
        || target.data != std::vector<std::int64_t>{2, 8, 8})
        return 3;
    auto value = refql::field<^^sample::value>;
    auto query = refql::select<sample>().where(value >= 3 && value < 7).limit(2);
    numbers::connection db{{1, 7, 4, 3, 5}};
    auto prepared = refql::prepare_select(db, query).value();
    static_assert(!has_stream<decltype(prepared), decltype(query)>);
    auto other = refql::select<sample>().where(value >= 1 && value < 5).limit(3);
    auto rebound = prepared.execute(other).value();
    if (rebound.size() != 3 || rebound[0].value != 1 || rebound[2].value != 3)
        return 2;
    if (refql::prepare_select(db, refql::select<sample>()))
        return 3;
    auto rows = refql::execute(db, query).value();
    if (rows.size() != 2 || rows[0].value != 4 || rows[1].value != 3)
        return 1;
    auto grouped = query.group_by(value).having(refql::count() >= 5)
        .order_by(refql::count().descending()).offset(1).project(value);
    if (auto result = refql::execute(db, grouped); result || result.error().code != 3)
        return 1;
    constexpr auto origin = refql::source<sample, struct series>;
    auto number = origin.column<^^sample::value>();
    auto joined = refql::select<sample_link>().inner_join(origin, refql::field<^^sample_link::number>);
    auto unsupported = refql::execute(db, joined.project(number));
    if (unsupported || unsupported.error().code != 2)
        return 1;
    auto mapped = joined.dynamic().project<summary>(refql::into<^^summary::number>(number));
    if (auto result = refql::execute(db, mapped); result || result.error().code != 2)
        return 1;
    auto scoped = joined.resolve(origin, "number").value();
    auto columns = joined.dynamic().project(scoped).value();
    if (auto result = refql::execute(db, columns); result || result.error().code != 2)
        return 1;
    auto qualified = refql::select(origin).where(number >= 3 && number < 7).limit(2);
    if (refql::execute(db, qualified.project(number)).value() != std::vector<std::int64_t>{4, 3})
        return 1;
    auto selected = refql::dynamic_field<sample>::resolve("number").value();
    // The compiled backend receives the same coordinates and slots for
    // a runtime key and a typed key, including inherited paging.
    auto runtime_group = query.dynamic().group_by(selected).value().having(refql::count() >= 5)
        .order_by(refql::count().descending()).offset(1).project(refql::group_keys);
    if (auto result = refql::execute(db, runtime_group); result || result.error().code != 3)
        return 1;
    auto dynamic = refql::dynamic_select<sample>();
    dynamic.where(selected.greater_equal(3).value()).where(value < 7).limit(2);
    auto result = refql::execute(db, dynamic).value();
    if (db.projected || result.size() != 2 || result[0].value != 4 || result[1].value != 3)
        return 1;

    auto runtime_value = dynamic.resolve_as<std::int64_t>("number").value();
    // A seven-node projection must fit in exactly one allocation, even
    // when a monotonic resource cannot recover intermediate buffers.
    alignas(refql::value_node) std::array<std::byte, 7 * sizeof(refql::value_node)> scratch;
    std::pmr::monotonic_buffer_resource tight(scratch.data(), scratch.size(), std::pmr::null_memory_resource());
    auto compact = refql::dynamic_select<sample>(tight).project((runtime_value + 1) * (runtime_value - 2));
    auto nodes = compact.projection.describe_values().front().nodes;
    if (nodes.size() != 7 || !refql::sql::ast::valid_links(nodes)
        || static_cast<const void*>(nodes.data()) != scratch.data()) return 7;
    auto calculation = query.project((value + 1) * 4);
    auto runtime_calculation = dynamic.project((runtime_value + 1) * 4);
    // Node storage comes from the caller's arena. Dispatch must borrow
    // exactly these buffers again even after copying and moving a query.
    std::array<std::byte, 16384> bytes;
    std::pmr::monotonic_buffer_resource arena(bytes.data(), bytes.size(), std::pmr::null_memory_resource());
    auto local = refql::dynamic_select<sample>(arena);
    local.where(value >= 3).where(value < 7).limit(2);
    auto computed = local.project((runtime_value + 1) * 4);
    auto duplicate = computed;
    auto moved = std::move(duplicate);
    auto arena_owned = [&](const void* p) {
        return !std::less<const void*>{}(p, bytes.data())
            && std::less<const void*>{}(p, bytes.data() + bytes.size());
    };
    auto first = computed.projection.describe_values().front().nodes.data();
    auto second = moved.projection.describe_values().front().nodes.data();
    if (first == second || !arena_owned(first) || !arena_owned(second)
        || !arena_owned(moved.base.description().predicate.data())
        || moved.projection.describe_values().front().nodes.data() != second) return 5;
    if (auto executed = refql::execute(db, moved); executed || executed.error().code != 4) return 6;
    auto expression_plan = refql::prepare_select(db, runtime_calculation).value();
    if (auto result = refql::execute(db, calculation); result || result.error().code != 4)
        return 1;
    if (auto result = expression_plan.execute(runtime_calculation); result || result.error().code != 4)
        return 1;

    // LIMIT applies to the single output row, not to the aggregate input.
    if (refql::execute(db, query.project(refql::count())).value() != std::vector<std::int64_t>{3}
        || refql::execute(db, dynamic.project(refql::count(value))).value() != std::vector<std::int64_t>{3})
        return 1;
    auto values = refql::execute(db, query.project(value)).value();
    if (!db.projected || values != std::vector<std::int64_t>{4, 3})
        return 1;
    auto summaries = refql::execute(db, dynamic.project<summary>()).value();
    if (!db.projected || summaries.size() != 2 || summaries[0].number != 4 || summaries[1].number != 3)
        return 1;

    db.projected = false;
    auto projected = query.project(selected).value();
    auto batch = refql::execute_batch(db, projected).value();
    auto slot = projected.projection.locate(value).value();
    if (!db.projected || batch.size() != 2 || batch[0].get(slot).value() != 4
        || batch[1].own().get(value).value() != 3)
        return 1;
    db.projected = false;
    auto runtime = refql::execute(db, projected).value();
    return db.projected && runtime.size() == 2
        && runtime[0].get<^^sample::value>().value() == 4
        && std::get<0>(runtime[1].get(selected).value()) == 3 ? 0 : 1;
}
