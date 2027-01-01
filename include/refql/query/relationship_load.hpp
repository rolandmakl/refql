#ifndef REFQL_RELATIONSHIP_LOAD_H
#define REFQL_RELATIONSHIP_LOAD_H

#include <stop_token>
#include <refql/query/relationship_plan.hpp>

namespace refql::detail {

inline auto interrupted_load()
{
    return refql::unexpected(error{-1, -1, "relationship loading cancelled", "include", {}, relationship_interrupted{}});
}

struct ordinary_storage {};
template<class Q, class Storage>
struct relation_storage
{
    using row = typename Q::row_type;
    using rows = std::vector<row>;
};

template<class Q>
using relation_projection_t = std::remove_cvref_t<decltype(relation_projection(std::declval<const Q&>()))>;

template<class Q>
struct relation_storage<Q, pmr::memory_resource>
{
    using row = typename pmr_decoder<relation_projection_t<Q>>::row_type;
};

template<class Edge>
using allocated_child = typename relation_storage<typename Edge::query_type, pmr::memory_resource>::row;

template<class Edge>
using allocated_group = std::conditional_t<Edge::single, std::optional<allocated_child<Edge>>,
                                          std::pmr::vector<allocated_child<Edge>>>;

template<class Base, class Mapping, class... Edges>
struct relation_storage<hierarchy<Base, Mapping, Edges...>, pmr::memory_resource>
{
    using components = std::tuple<typename relation_storage<Base, pmr::memory_resource>::row, allocated_group<Edges>...>;
    using row = typename decltype(Mapping::template allocated<components>())::type;
    using rows = std::pmr::vector<row>;
};

template<hierarchy_query Q>
struct result_storage<Q> : std::type_identity<typename relation_storage<Q, pmr::memory_resource>::row> {};

template<class Q, class Storage>
using stored_rows = typename relation_storage<Q, Storage>::rows;

template<class Container, class Storage>
Container container_for(Storage memory)
{
    if constexpr (std::same_as<Storage, pmr::memory_resource> && requires { typename Container::allocator_type; })
        return Container(&memory.resource);
    else
        return Container{};
}

// The extra association position follows the requested columns. The planner
// knows their exact order, even when the page wrapper renamed the SQL fields.
template<class T>
auto relation_layout()
{
    column_layout<T> layout(std::in_place);
    int column = 0;
    for (auto& index : *layout) index = column++;
    return layout;
}

template<class T>
struct full_relation_decoder
{
    column_layout<T> columns = relation_layout<T>();
    auto decode(const auto& row)
    {
        return decode_record<T>(row, [](std::string message) { return relation_error(std::move(message)); }, columns);
    }
};

template<class P, class Storage>
auto relation_decoder(const P& projection, Storage memory)
{
    using T = typename P::row_type;
    if constexpr (std::same_as<Storage, pmr::memory_resource>) {
        using decoder = pmr_decoder<P>;
        if constexpr (requires(decoder d) { d.columns; })
            return decoder{&memory.resource, relation_layout<T>()};
        else if constexpr (typed_output<P>)
            return decoder{&memory.resource};
        else
            return decoder{&memory.resource, {projection.fields().begin(), projection.fields().end()}};
    } else if constexpr (requires { projection.make_decoder(); }) {
        return full_relation_decoder<T>{};
    } else {
        return projection;
    }
}

template<class Parent, class Output>
struct projected_parent_row
{
    Parent keys;
    Output value;
};

template<class T>
const T& key_source(const T& row) { return row; }

template<class P, class R>
const P& key_source(const projected_parent_row<P, R>& row) { return row.keys; }

template<class T>
T&& take_parent(T& row) { return std::move(row); }

template<class P, class R>
R&& take_parent(projected_parent_row<P, R>& row) { return std::move(row.value); }

template<class Q, class Decoder>
struct hidden_decoder
{
    using parent = typename Q::entity_type;
    using entity = entity_descriptor<parent>;
    Decoder decoder;
    std::vector<std::size_t> fields;
    int first;

    auto decode(const auto& row)
    {
        auto value = decoder.decode(row);
        using output = projected_parent_row<parent, typename decltype(value)::value_type>;
        if (!value) return result<output>(refql::unexpected(std::move(value.error())));
        parent keys{};
        int index = first;
        for (auto column : fields) {
            template for (constexpr auto i : std::views::iota(std::size_t{}, entity::members.size())) {
                if (column == i) {
                    auto key = read_projected_value<parent, i>(row, index++);
                    if (!key) return result<output>(refql::unexpected(std::move(key.error())));
                    keys.[:entity::members[i]:] = std::move(*key);
                }
            }
        }
        return result<output>(output{std::move(keys), std::move(*value)});
    }
};

template<class Q>
auto make_relation_decoder(const Q& q, auto memory)
{
    const auto& projection = relation_projection(q);
    auto decoder = relation_decoder(projection, memory);
    if constexpr (projected_parent<Q>)
        return hidden_decoder<Q, decltype(decoder)>{std::move(decoder), association_fields(q),
                                                   static_cast<int>(projection.fields().size())};
    else
        return decoder;
}

template<class Q, class Storage>
struct relation_leaf : std::type_identity<typename relation_projection_t<Q>::row_type> {};

template<class Q>
struct relation_leaf<Q, pmr::memory_resource> : std::type_identity<typename pmr_decoder<relation_projection_t<Q>>::row_type> {};

template<class Q, class Storage>
using relation_row = typename relation_leaf<Q, Storage>::type;

template<class Q, class Storage>
using decoded_row = std::conditional_t<projected_parent<Q>,
    projected_parent_row<typename Q::entity_type, relation_row<Q, Storage>>, relation_row<Q, Storage>>;

template<class T, class Parent>
result<void> bind_parent(auto& writer, int slot, const Parent& row, std::size_t column)
{
    using entity = entity_descriptor<T>;
    template for (constexpr auto i : std::views::iota(std::size_t{}, entity::members.size())) {
        if (column == i) {
            if constexpr (std::same_as<T, Parent>)
                return bind_value(writer, slot, row.[:entity::members[i]:]);
            else
                return bind_value(writer, slot, row.[:record_descriptor<Parent>::members[i]:]);
        }
    }
    return relation_error("invalid parent column");
}

template<class Handle, class Storage>
struct hierarchy_loader
{
    relation_steps<Handle>& steps;
    Storage memory;
    std::stop_token stop;
    std::size_t next = 1;

    template<class Edge>
    result<void> load(const Edge& edge, const auto& parents, auto& groups)
    {
        auto& step = steps[next++];
        using child = decoded_row<typename Edge::query_type, Storage>;
        auto decoder = make_relation_decoder(edge.query, memory);
        const int position = step.projection.fields.empty()
            ? static_cast<int>(entity_descriptor<typename Edge::query_type::entity_type>::members.size())
            : static_cast<int>(step.projection.fields.size());
        std::vector<child> children;
        std::vector<std::size_t> owners;
        for (std::size_t begin = 0; begin < parents.size(); begin += step.capacity) {
            if (stop.stop_requested()) return interrupted_load();
            const auto count = std::min(step.capacity, parents.size() - begin);
            auto write = [&](auto& writer) -> result<void> {
                int slot = 1;
                for (std::size_t i = 0; i < step.capacity; ++i) {
                    const auto& parent = parents[begin + (i < count ? i : 0)];
                    for (auto part : edge.parts) {
                        auto column = Edge::single ? part.local : part.target;
                        auto bound = bind_parent<typename Edge::parent>(writer, slot++, key_source(parent), column);
                        if (!bound) return bound;
                    }
                }
                auto status = bind_value(writer, slot++, static_cast<int>(count));
                visit_relation(edge.query, [&](const auto& value) {
                    if (status) status = bind_value(writer, slot++, value);
                });
                return status;
            };
            auto read = [&](const auto& row) -> result<void> {
                auto pos = read_value<int>(row, position);
                if (!pos) return refql::unexpected(std::move(pos.error()));
                if (*pos < 0 || std::size_t(*pos) >= count)
                    return relation_error("invalid relationship position");
                auto value = decoder.decode(row);
                if (!value) return refql::unexpected(std::move(value.error()));
                owners.push_back(begin + *pos);
                children.push_back(std::move(*value));
                return {};
            };
            if (auto status = execute_select(step.statement, {{}, write, read, children}); !status)
                return status;
        }
        auto distribute = [&](auto& values) -> result<void> {
            if constexpr (!Edge::single) {
                std::vector<std::size_t> counts(parents.size());
                for (auto i : owners) ++counts[i];
                for (std::size_t i = 0; i < counts.size(); ++i)
                    groups[i].reserve(counts[i]);
            }
            for (std::size_t i = 0; i < owners.size(); ++i) {
                auto& group = groups[owners[i]];
                if constexpr (Edge::single) {
                    if (group) return relation_error("multiple rows matched a to_one relationship");
                    group.emplace(std::move(values[i]));
                } else {
                    group.push_back(std::move(values[i]));
                }
            }
            return {};
        };
        if constexpr (hierarchy_query<typename Edge::query_type>) {
            auto result = assemble(edge.query, children);
            if (!result) return refql::unexpected(std::move(result.error()));
            return distribute(*result);
        } else {
            return distribute(children);
        }
    }

    template<class Q, class Rows>
    auto assemble(const Q& q, Rows& parents) -> result<stored_rows<Q, Storage>>
    {
        using tuple = typename std::conditional_t<std::same_as<Storage, pmr::memory_resource>,
            relation_storage<Q, Storage>, Q>::components;
        using result_rows = stored_rows<Q, Storage>;
        using output = typename result_rows::value_type;
        constexpr auto count = std::tuple_size_v<tuple> - 1;
        auto groups = []<std::size_t... I>(std::index_sequence<I...>) {
            return std::tuple<std::vector<std::tuple_element_t<I + 1, tuple>>...>{};
        }(std::make_index_sequence<count>{});
        template for (constexpr auto i : std::views::iota(std::size_t{}, count)) {
            auto& column = std::get<i>(groups);
            column.reserve(parents.size());
            using group = std::tuple_element_t<i + 1, tuple>;
            for (std::size_t n = 0; n < parents.size(); ++n)
                column.push_back(container_for<group>(memory));
            auto status = load(std::get<i>(q.edges), parents, column);
            if (!status) return refql::unexpected(std::move(status.error()));
        }
        if (stop.stop_requested()) return interrupted_load();
        auto rows = container_for<result_rows>(memory);
        rows.reserve(parents.size());
        for (std::size_t n = 0; n < parents.size(); ++n) {
            auto parts = std::apply([&](auto&... column) {
                return tuple{take_parent(parents[n]), std::move(column[n])...};
            }, groups);
            rows.push_back(Q::mapping::template assemble<output>(std::move(parts)));
        }
        return rows;
    }

    template<class Q>
    auto run(const Q& q, std::int64_t size = 0, std::int64_t offset = 0)
        -> result<stored_rows<Q, Storage>>
    {
        if (stop.stop_requested()) return interrupted_load();
        auto& step = steps.front();
        auto write = [&](auto& writer) -> result<void> {
            auto remaining = size ? relation_parameters(q) - step.clauses.limit - step.clauses.offset
                                  : std::numeric_limits<std::size_t>::max();
            int slot = 1;
            result<void> status;
            auto bind = [&](const auto& value) {
                if (status && std::size_t(slot) <= remaining)
                    status = bind_value(writer, slot++, value);
            };
            visit_relation(q, bind);
            if (!size) return status;
            if (status) status = bind_value(writer, slot++, size);
            if (status) status = bind_value(writer, slot, offset);
            return status;
        };
        auto decoder = make_relation_decoder(q, memory);
        std::vector<decoded_row<Q, Storage>> parents;
        if constexpr (std::same_as<Storage, pmr::memory_resource>)
            parents.reserve(size ? std::min<std::size_t>(size, memory.reserve_rows) : memory.reserve_rows);
        auto records = collect_decoded(size ? *step.page : step.statement, {}, write, decoder, std::move(parents));
        if (!records) return refql::unexpected(std::move(records.error()));
        return assemble(q, *records);
    }
};

} // namespace refql::detail

#endif // REFQL_RELATIONSHIP_LOAD_H
