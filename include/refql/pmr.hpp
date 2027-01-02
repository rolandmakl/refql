#ifndef REFQL_PMR_H
#define REFQL_PMR_H

#include <memory>

#include <refql/detail/pmr.hpp>
#include <refql/view.hpp>
#include <refql/query.hpp>
#include <refql/crud.hpp>
#include <refql/detail/record_source.hpp>

namespace refql {

namespace pmr {

/// Non-owning result storage. The resource must outlive every consumer.
struct memory_resource
{
    std::pmr::memory_resource& resource;
    std::size_t reserve_rows = 0;

    template<class T>
    auto decoder() const;

    template<class T>
    vector<T> rows() const
    {
        vector<T> values(&resource);
        if (reserve_rows)
            values.reserve(reserve_rows);
        return values;
    }
};

} // namespace pmr

using pmr::memory_resource;

namespace detail {

template<class T> struct pmr_field { using type = T; };
template<> struct pmr_field<std::string> { using type = pmr::string; };
template<> struct pmr_field<std::vector<std::byte>> { using type = pmr::bytes; };
template<owning_document T> struct pmr_field<T> { using type = document<T::binary, pmr::string>; };
template<class T> struct pmr_field<std::optional<T>>
{
    using type = std::optional<typename pmr_field<T>::type>;
};

template<class T>
using pmr_field_t = typename pmr_field<T>::type;

template<reflected_record T>
struct pmr_shape
{
    struct type;
    consteval {
        std::vector<std::meta::info> fields;
        template for (constexpr auto field : entity_descriptor<T>::members) {
            using member = [:std::meta::type_of(field):];
            fields.push_back(std::meta::data_member_spec(^^pmr_field_t<member>,
                {.name = std::meta::identifier_of(field)}));
        }
        std::meta::define_aggregate(^^type, fields);
    }

    friend auto pmr_origin(const type&) { return std::type_identity<T>{}; }
};

template<class Output>
Output copy_field(const auto& value, std::pmr::memory_resource& resource)
{
    if constexpr (is_optional<Output>) {
        if (!value)
            return std::nullopt;
        return Output(std::in_place, copy_field<typename Output::value_type>(*value, resource));
    } else if constexpr (owning_document<Output>) {
        return Output(value.text(), resource);
    } else if constexpr (pmr_column<Output>) {
        return pmr_copy(value, resource);
    } else if constexpr (std::uses_allocator_v<Output, std::pmr::polymorphic_allocator<>>) {
        return std::make_obj_using_allocator<Output>(std::pmr::polymorphic_allocator<>(&resource), value);
    } else {
        return value;
    }
}

template<class Output, std::size_t I, class T>
auto materialize_member(const T& input, std::pmr::memory_resource& resource)
{
    constexpr auto from = entity_descriptor<T>::members[I];
    constexpr auto to = record_descriptor<Output>::members[I];
    using field = [:std::meta::type_of(to):];
    return copy_field<field>(input.[:from:], resource);
}

} // namespace detail

namespace pmr {

/// Persisted members of T with allocator-aware text and binary storage.
template<reflected_record T>
using record = typename detail::pmr_shape<T>::type;

/// Direct construction matters: assigning into default-constructed PMR members
/// would retain their original allocator. The caller owns the resource.
template<reflected_record T>
[[nodiscard]] auto materialize(const T& input, std::pmr::memory_resource& resource)
{
    auto origin = [&] {
        if constexpr (requires { view_origin(input); })
            return view_origin(input);
        else if constexpr (requires { pmr_origin(input); })
            return pmr_origin(input);
        else
            return std::type_identity<T>{};
    };
    using source = typename decltype(origin())::type;
    using output = record<source>;
    constexpr auto size = record_descriptor<output>::members.size();
    return [&]<std::size_t... I>(std::index_sequence<I...>) {
        return output{detail::materialize_member<output, I>(input, resource)...};
    }(std::make_index_sequence<size>{});
}

} // namespace pmr

// Source compatibility with the original C18 API.
template<reflected_record T>
using pmr_record = pmr::record<T>;

template<reflected_record T>
[[nodiscard]] auto materialize_pmr(const T& input, std::pmr::memory_resource& resource)
{
    return pmr::materialize(input, resource);
}

namespace detail {

template<class Row>
struct pmr_reader
{
    const Row& row;
    std::pmr::memory_resource& resource;
};

template<class T, class Row>
result<pmr_field_t<T>> read_value(const pmr_reader<Row>& source, int index)
{
    using output = pmr_field_t<T>;
    if constexpr (requires { read_value<output>(source.row, index, source.resource); }) {
        return read_value<output>(source.row, index, source.resource);
    } else {
        static_assert(std::same_as<output, T>, "include the backend pmr.hpp for allocator-aware decoding");
        using field = typename unwrap_optional<T>::type;
        if constexpr (std::uses_allocator_v<field, std::pmr::polymorphic_allocator<>>) {
            return read_value<T>(source.row, index).transform([&](T&& value) {
                return copy_field<T>(value, source.resource);
            });
        } else {
            return read_value<T>(source.row, index);
        }
    }
}

template<class Projection>
struct pmr_decoder
{
    using source = typename Projection::row_type;
    using row_type = pmr::record<source>;
    std::pmr::memory_resource* resource;
    column_layout<source> columns{};

    // Construct fields in place. In particular, assignment into an empty
    // string would silently keep the process default allocator.
    template<std::size_t I = 0>
    result<row_type> fields(const auto& row, auto&&... previous) const
    {
        if constexpr (I == entity_descriptor<source>::members.size()) {
            return row_type{std::move(previous)...};
        } else {
            auto value = read_projected_value<source, I>(row, (*columns)[I]);
            if (!value)
                return refql::unexpected(std::move(value.error()));
            return fields<I + 1>(row, std::move(previous)..., std::move(*value));
        }
    }

    result<row_type> decode(const auto& row)
    {
        if (!columns) {
            auto matched = resolve_columns(row, entity_descriptor<source>::names, [](std::string message) {
                return refql::unexpected(error{-1, -1, std::move(message), "read_record"});
            });
            if (!matched)
                return refql::unexpected(std::move(matched.error()));
            columns = *matched;
        }
        return fields(pmr_reader{row, *resource});
    }
};

template<class T, class Scope, class First, class... Rest>
struct pmr_decoder<positional_projection<T, Scope, First, Rest...>>
{
    using first = pmr_field_t<output_type<Scope, First>>;
    using row_type = std::conditional_t<sizeof...(Rest) == 0, first,
        std::tuple<first, pmr_field_t<output_type<Scope, Rest>>...>>;
    std::pmr::memory_resource* resource;

    result<row_type> decode(const auto& row) const
    {
        if constexpr (sizeof...(Rest) == 0)
            return selection<Scope, First>::read(pmr_reader{row, *resource}, 0);
        else
            return decode_tuple<Scope, row_type, First, Rest...>(pmr_reader{row, *resource}, 0);
    }
};

template<class T, class Scope, class R, class... Bindings>
struct pmr_decoder<mapped_projection<T, Scope, R, Bindings...>>
{
    using row_type = pmr::record<R>;
    std::pmr::memory_resource* resource;

    result<row_type> decode(const auto& row) const
    {
        auto output = [&]<std::size_t... I>(std::index_sequence<I...>) {
            return row_type{std::make_obj_using_allocator<pmr_field_t<member_at<R, I>>>(
                std::pmr::polymorphic_allocator<>(resource))...};
        }(std::make_index_sequence<entity_descriptor<R>::members.size()>{});
        return mapped_projection<T, Scope, R, Bindings...>::template decode_as<row_type>(
            pmr_reader{row, *resource}, std::move(output));
    }
};

template<class... Values>
auto pmr_cells(std::variant<Values...>*) -> std::pmr::vector<std::variant<pmr_field_t<Values>...>>;

template<class Scope>
using cell_storage = decltype(pmr_cells(static_cast<row_variant<Scope>*>(nullptr)));

template<class T, class Scope>
struct pmr_decoder<dynamic_projection<T, Scope>>
{
    using row_type = dynamic_row<T, Scope, cell_storage<Scope>>;
    std::pmr::memory_resource* resource;
    std::vector<projection_term> fields;

    result<row_type> decode(const auto& row) const
    {
        return dynamic_projection<T, Scope>::template decode_fields<cell_storage<Scope>>(
            pmr_reader{row, *resource}, fields, resource);
    }
};

template<class T, class Scope, class... Items>
struct pmr_decoder<dynamic_group_projection<T, Scope, Items...>>
{
    using keys = selection_scope_t<T, Scope>;
    using key_row = dynamic_row<T, keys, cell_storage<keys>>;
    using row_type = std::conditional_t<sizeof...(Items) == 0, key_row,
        std::tuple<key_row, pmr_field_t<output_type<Scope, Items>>...>>;
    std::pmr::memory_resource* resource;
    std::vector<projection_term> fields;

    result<row_type> decode(const auto& row) const
    {
        auto count = fields.size() - sizeof...(Items);
        pmr_reader source{row, *resource};
        auto key = dynamic_projection<T, keys>::template decode_fields<cell_storage<keys>>(
            source, std::span(fields).first(count), resource);
        if constexpr (!sizeof...(Items)) {
            return key;
        } else {
            if (!key)
                return refql::unexpected(std::move(key.error()));
            return decode_tuple<Scope, row_type, Items...>(source, static_cast<int>(count), std::move(*key));
        }
    }
};

template<class T, class Scope>
auto pmr_batch(auto& db, const dynamic_projection<T, Scope>& projection, select_description description,
               auto& write, pmr::memory_resource memory) -> result<dynamic_batch<T, Scope, cell_storage<Scope>>>
{
    batch_collector<T, Scope, cell_storage<Scope>> collector(projection.fields(), &memory.resource);
    collector.reserve(memory.reserve_rows);
    auto read = [&](const auto& row) {
        return collector.append(pmr_reader{row, memory.resource}, projection.fields());
    };
    auto status = execute_select(db, {description, write, read, collector});
    if (!status)
        return refql::unexpected(std::move(status.error()));
    return std::move(collector.rows);
}

template<retrieval Mode, class Projection>
auto dispatch_pmr(auto& db, const Projection& projection, select_description description, auto& write,
                  pmr::memory_resource memory, const auto&... options)
{
    if constexpr (Mode == retrieval::pmr_batch) {
        return pmr_batch(db, projection, description, write, memory);
    } else {
        using decoder = pmr_decoder<Projection>;
        using row_type = typename decoder::row_type;
        auto make = [&] {
            if constexpr (typed_output<Projection>)
                return decoder{&memory.resource};
            else
                return decoder{&memory.resource, {projection.fields().begin(), projection.fields().end()}};
        };
        if constexpr (Mode == retrieval::pmr_lazy) {
            auto cursor = open_select(db, {description, write}, options...);
            using rows = result_set<row_type, typename decltype(cursor)::value_type, decoder>;
            if (!cursor)
                return result<rows>{refql::unexpected(std::move(cursor.error()))};
            return result<rows>{std::in_place, std::move(*cursor), make()};
        } else {
            auto reader = make();
            return collect_decoded(db, description, write, reader, memory.rows<row_type>());
        }
    }
}

template<retrieval Mode, read_query Q>
auto run_pmr(auto& db, const Q& query, pmr::memory_resource memory, const auto&... options)
{
    return describe_read(db, query, [&](select_description d) {
        read_bindings<Q> bindings{query};
        auto write = query_writer(bindings, "select");
        return dispatch_pmr<Mode>(db, output_of(query), d, write, memory, options...);
    });
}

} // namespace detail

template<detail::read_query Q>
[[nodiscard]] auto execute(auto& db, const Q& query, pmr::memory_resource memory)
{
    return detail::run_pmr<detail::retrieval::pmr_eager>(db, query, memory);
}

template<detail::read_query Q> requires detail::batch_projection<detail::output_of_t<Q>>
[[nodiscard]] auto execute_batch(auto& db, const Q& query, pmr::memory_resource memory)
{
    return detail::run_pmr<detail::retrieval::pmr_batch>(db, query, memory);
}

template<class DB, detail::read_query Q, class... Options> requires detail::cursor_backend<DB, Options...>
[[nodiscard]] auto stream(DB& db, const Q& query, pmr::memory_resource memory, const Options&... options)
{
    return detail::run_pmr<detail::retrieval::pmr_lazy>(db, query, memory, options...);
}

namespace pmr {

/// Reuse raw column positions within one execution, including reordered SELECT lists.
template<reflected_record T>
class record_decoder
{
    detail::pmr_decoder<detail::record_projection<T>> decoder_;
    detail::record_source source_;

public:
    using row_type = record<T>;
    explicit record_decoder(std::pmr::memory_resource& resource) : decoder_{&resource} {}

    [[nodiscard]] result<row_type> decode(const auto& row)
    {
        if constexpr (requires { change_record_source(row, source_); }) {
            if (change_record_source(row, source_))
                decoder_.columns.reset();
        } else {
            decoder_.columns.reset();
        }
        return decoder_.decode(row);
    }
};

template<class T>
auto memory_resource::decoder() const
{
    return record_decoder<T>(resource);
}

} // namespace pmr

template<reflected_record T>
using pmr_record_decoder = pmr::record_decoder<T>;

template<detail::read_query Q>
[[nodiscard]] auto first(auto& db, const Q& query, pmr::memory_resource memory)
{
    return detail::read_single(stream(db, query, memory), false);
}

template<detail::read_query Q>
[[nodiscard]] auto one(auto& db, const Q& query, pmr::memory_resource memory)
{
    return detail::read_single(stream(db, query, memory), true);
}

template<detail::executable_mutation Q, class P>
[[nodiscard]] auto execute(auto& db, const detail::returning_write<Q, P>& query, pmr::memory_resource memory)
{
    return detail::prepare_mutation<true>(db, query).and_then([&](auto&& plan) { return plan.execute(query, memory); });
}

template<detail::insert_command Q, class P>
[[nodiscard]] auto execute(auto& db, const detail::returning_write<Q, P>& query, pmr::memory_resource memory)
{
    if (query.fields().empty())
        return result<std::pmr::vector<typename detail::pmr_decoder<P>::row_type>>{
            refql::unexpected(error{-1, -1, "empty RETURNING projection", "insert"})};
    return detail::run_insert(db, query, [&](auto& handle, auto& write) {
        return detail::dispatch_pmr<detail::retrieval::pmr_eager>(handle, query.projection, {}, write, memory);
    });
}

template<crud_entity T, class K> requires detail::lookup_key<T, K>
[[nodiscard]] auto find(auto& db, const K& key, pmr::memory_resource memory)
{
    return detail::find_impl<T, pmr::record<T>>(db, describe_table(db, std::type_identity<T>{}), key,
                                               memory.decoder<T>());
}

template<crud_entity T>
[[nodiscard]] auto list(auto& db, pmr::memory_resource memory)
{
    return detail::list_impl<T>(db, describe_table(db, std::type_identity<T>{}), memory.decoder<T>(),
                                memory.rows<pmr::record<T>>());
}

template<crud_entity T, class DB, std::ranges::contiguous_range R, class Policy = detail::default_bulk>
    requires std::ranges::sized_range<R> && detail::lookup_key<T, std::ranges::range_value_t<R>>
          && detail::lookup_policy<T, DB, Policy>
[[nodiscard]] auto find_many(DB& db, R&& keys, pmr::memory_resource memory, Policy options = {})
    -> result<std::pmr::vector<std::optional<pmr::record<T>>>>
{
    if (std::ranges::empty(keys))
        return std::pmr::vector<std::optional<pmr::record<T>>>(&memory.resource);
    return detail::run_key_groups<T, crud_operation::find>(db, std::ranges::size(keys), options,
        [&](auto& plan) { return detail::execute_keys<T>(plan, keys, memory); });
}

template<class DB, std::ranges::contiguous_range R, class Policy = detail::default_bulk>
    requires std::ranges::sized_range<R>
          && ((detail::grouped_insert<std::ranges::range_value_t<R>, Policy>
               && detail::bulk_options<Policy>::output == bulk_output::keys)
              || detail::ordered_insert_policy<DB, std::ranges::range_value_t<R>, Policy>)
[[nodiscard]] auto insert_many(DB& db, R&& objects, pmr::memory_resource memory, Policy options = {})
    -> result<std::pmr::vector<key_type_t<std::ranges::range_value_t<R>>>>
{
    using T = std::ranges::range_value_t<R>;
    std::span<const T> input(objects);
    std::pmr::vector<key_type_t<T>> keys(&memory.resource);
    if constexpr (detail::grouped_insert<T, Policy>) {
        return detail::insert_groups(db, input, std::move(options), std::move(keys), memory);
    } else {
        if (input.empty())
            return keys;
        auto prepared = detail::prepare_ordered<T>(db, input.size(), options, ordered_use::immediate);
        if (!prepared)
            return refql::unexpected(std::move(prepared.error()));
        return prepared->execute(input, memory);
    }
}

} // namespace refql

#endif // REFQL_PMR_H
