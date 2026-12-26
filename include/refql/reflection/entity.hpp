#ifndef REFQL_ENTITY_H
#define REFQL_ENTITY_H

#include <algorithm>
#include <array>
#include <meta>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string_view>
#include <vector>

#include <refql/detail/integer.hpp>
#include <refql/detail/optional.hpp>
#include <refql/metadata.hpp>
#include <refql/reflection/record.hpp>

namespace refql {

namespace detail {

struct identifier
{
    const char* text;

    template<std::size_t N>
    consteval identifier(const char (&literal)[N])
    {
        const std::string_view name(literal, N - 1);
        if (name.empty() || name.contains('\0') || literal[N - 1] != '\0')
            throw "refql: expected a nonempty identifier without embedded NULs";
        text = std::define_static_string(name);
    }
};

} // namespace detail

struct table { detail::identifier name; };
struct sql_view { detail::identifier name; };
struct references { std::meta::info target; };
struct column { detail::identifier name; };
struct primary_key { bool generated = false; };
struct unique {};
struct indexed {};
struct not_null {};
struct transient {};

// A type-level annotation uses persisted names because the members have
// not yet been declared. Resolve them once, while building the descriptor.
struct index_field
{
    detail::identifier name;
    index_order order;

    template<std::size_t N>
    consteval index_field(const char (&field)[N], index_order direction = index_order::native)
        : name{field}, order(direction) {}
};

template<std::size_t N>
consteval index_field asc(const char (&name)[N]) { return {name, index_order::ascending}; }

template<std::size_t N>
consteval index_field desc(const char (&name)[N]) { return {name, index_order::descending}; }

struct composite_index
{
    const index_field* terms;
    std::size_t size;

    template<class... Fields>
    consteval composite_index(const Fields&... fields)
        : terms(std::define_static_array(std::array<index_field, sizeof...(Fields)>{
              index_field{fields}...}).data()), size(sizeof...(Fields))
    {
        static_assert(sizeof...(Fields) >= 2, "refql: a composite index needs at least two columns");
    }
};

struct foreign_key
{
    std::meta::info target;
    referential_action on_delete = referential_action::none;
    referential_action on_update = referential_action::none;
};

namespace detail {

template<class A>
consteval std::optional<A> annotation(std::meta::info entity)
{
    const auto matches = std::meta::annotations_of_with_type(entity, ^^A);
    if (matches.size() > 1)
        throw "refql: repeated annotation";
    if (matches.empty())
        return std::nullopt;
    return std::meta::extract<A>(matches.front());
}

consteval bool has_column_attributes(std::meta::info entity)
{
    return annotation<column>(entity) || annotation<primary_key>(entity)
        || annotation<unique>(entity) || annotation<indexed>(entity)
        || annotation<not_null>(entity) || annotation<foreign_key>(entity)
        || annotation<references>(entity);
}

consteval std::optional<foreign_key> link_of(std::meta::info field)
{
    auto fk = annotation<foreign_key>(field);
    if (auto link = annotation<references>(field)) {
        if (fk)
            throw "refql: choose either references or foreign_key";
        return foreign_key{link->target};
    }
    return fk;
}

template<reflected_record T>
consteval auto persisted_members()
{
    if (has_column_attributes(^^T) || annotation<transient>(^^T))
        throw "refql: field annotation on a record type";

    const bool view = annotation<sql_view>(^^T).has_value();
    if (view && (annotation<table>(^^T)
        || !std::meta::annotations_of_with_type(^^T, ^^composite_index).empty()))
        throw "refql: SQL view cannot declare a table or index";

    constexpr auto context = std::meta::access_context::unchecked();
    for (auto member : std::meta::members_of(^^T, context)) {
        if (std::meta::is_variable(member) && (has_column_attributes(member)
            || annotation<transient>(member) || annotation<table>(member) || annotation<sql_view>(member)
            || !std::meta::annotations_of_with_type(member, ^^composite_index).empty()))
            throw "refql: annotation on a static data member";
    }

    std::vector<std::meta::info> members;
    for (auto field : record_descriptor<T>::members) {
        if (!std::meta::annotations_of_with_type(field, ^^composite_index).empty())
            throw "refql: composite index belongs on the record type";
        if (view && (annotation<foreign_key>(field) || annotation<primary_key>(field)
            || annotation<indexed>(field) || annotation<unique>(field)))
            throw "refql: SQL view cannot declare constraints or indexes, use references for joins";
        if (annotation<sql_view>(field))
            throw "refql: sql_view annotation belongs on the record type";
        if (annotation<table>(field))
            throw "refql: table annotation belongs on the record type";
        if (annotation<transient>(field)) {
            if (has_column_attributes(field))
                throw "refql: transient field cannot have column attributes";
            continue;
        }
        members.push_back(field);
    }
    return members;
}

consteval std::string_view table_name_of(std::meta::info type)
{
    if (auto view = annotation<sql_view>(type)) {
        if (annotation<table>(type))
            throw "refql: conflicting table and sql_view annotations";
        return view->name.text;
    }
    if (auto renamed = annotation<table>(type))
        return renamed->name.text;
    return std::meta::has_identifier(type) ? std::meta::identifier_of(type) : std::string_view{};
}

consteval std::string_view column_name_of(std::meta::info field)
{
    if (auto renamed = annotation<column>(field))
        return renamed->name.text;
    return std::meta::identifier_of(field);
}

template<std::meta::info Field>
consteval std::optional<reference_metadata> describe_reference()
{
    constexpr auto fk = link_of(Field);
    if constexpr (!fk) {
        return std::nullopt;
    } else if constexpr (!std::meta::is_nonstatic_data_member(fk->target)) {
        static_assert(false, "refql: foreign key target must be a non-static data member");
    } else {
        constexpr auto target = fk->target;
        constexpr auto parent = std::meta::parent_of(target);
        using owner = [:parent:];
        using source_type = [:std::meta::type_of(Field):];
        using target_type = [:std::meta::type_of(target):];
        static_assert(reflected_record<owner>, "refql: foreign key target requires a record");
        static_assert(!annotation<transient>(target), "refql: foreign key target is transient");
        constexpr bool logical = annotation<references>(Field).has_value();
        static_assert(logical || !annotation<sql_view>(parent), "refql: foreign key cannot target a view");
        static_assert(logical || annotation<primary_key>(target) || annotation<unique>(target),
                      "refql: foreign key target must be primary or unique");
        static_assert(std::same_as<typename unwrap_optional<source_type>::type,
                                   typename unwrap_optional<target_type>::type>,
                      "refql: incompatible foreign key types");
        static_assert(!table_name_of(parent).empty(), "refql: foreign key target needs a table name");

        for (auto action : {fk->on_delete, fk->on_update}) {
            if (action > referential_action::set_default || action < referential_action::none)
                throw "refql: unknown referential action";
            // M4 has no SQL DEFAULT clauses, so SET DEFAULT would write NULL.
            if (!is_optional<source_type> && (action == referential_action::set_null
                                             || action == referential_action::set_default))
                throw "refql: SET NULL or SET DEFAULT requires an optional foreign key";
        }

        return reference_metadata{table_name_of(parent), column_name_of(target), fk->on_delete, fk->on_update, logical};
    }
}

template<std::meta::info Field>
consteval column_metadata describe_column()
{
    using type = [:std::meta::type_of(Field):];
    constexpr bool nullable = is_optional<type>;
    constexpr auto policy = annotation<primary_key>(Field);
    constexpr bool key = policy.has_value();
    constexpr bool generated = key && policy->generated;
    static_assert(!generated || std::same_as<type, std::int64_t>,
                  "refql: generated key requires std::int64_t");
    constexpr bool distinct = annotation<unique>(Field).has_value();
    constexpr bool index = annotation<indexed>(Field).has_value();
    static_assert(!nullable || !key, "refql: primary key cannot be optional");
    static_assert(!nullable || !annotation<not_null>(Field),
                  "refql: not_null conflicts with std::optional");
    static_assert(!key || !distinct, "refql: primary key already implies unique");
    static_assert(!index || !(key || distinct), "refql: key or unique column already indexed");
    return {
        .name = column_name_of(Field),
        .nullable = nullable,
        .primary_key = key,
        .generated = generated,
        .unique = distinct,
        .indexed = index,
        .reference = describe_reference<Field>(),
        .integer = integer_value<typename unwrap_optional<type>::type>
    };
}

} // namespace detail

template<class T>
concept view_entity = reflected_record<T> && (detail::annotation<sql_view>(^^T).has_value());

template<class T>
concept table_entity = reflected_record<T> && !view_entity<T>;

/// Persisted identifier with static storage. Quoting belongs to the backend.
consteval std::string_view sql_name_of(std::meta::info entity)
{
    if (std::meta::is_nonstatic_data_member(entity)) {
        if (detail::annotation<transient>(entity) || !std::meta::is_public(entity)
            || std::meta::is_bit_field(entity))
            throw "refql: expected a persisted field";
        return detail::column_name_of(entity);
    }
    if (std::meta::is_variable(entity))
        entity = std::meta::type_of(entity);
    if (std::meta::is_type(entity)) {
        auto type = std::meta::dealias(std::meta::remove_cvref(entity));
        if (std::meta::is_class_type(type)) {
            auto name = detail::table_name_of(type);
            if (!name.empty())
                return name;
        }
    }
    throw "refql: expected a named record or persisted member";
}

template<reflected_record T>
consteval std::string_view sql_name_of() { return sql_name_of(^^T); }

template<reflected_record T>
consteval std::string_view sql_name_of(const T&) { return sql_name_of<T>(); }

// Relational view of a record. The raw record_descriptor still sees every field.
/// Compile-time persisted member and constraint metadata. Transient members are excluded.
template<reflected_record T>
struct entity_descriptor
{
    static constexpr auto members = std::define_static_array(detail::persisted_members<T>());
    static_assert(!members.empty(), "refql: an entity needs at least one persisted field");

    static constexpr auto table_name = detail::table_name_of(^^T);

    static constexpr auto columns = [] consteval {
        std::array<column_metadata, members.size()> result{};
        std::size_t i = 0;
        bool has_key = false;
        template for (constexpr auto field : members) {
            constexpr auto metadata = detail::describe_column<field>();
            if (metadata.primary_key && has_key)
                throw "refql: multiple primary keys are unsupported";
            has_key |= metadata.primary_key;
            result[i++] = metadata;
        }
        return result;
    }();

    static constexpr std::size_t key_index = [] consteval {
        for (std::size_t i = 0; i < columns.size(); ++i)
            if (columns[i].primary_key)
                return i;
        return columns.size();
    }();

    static constexpr auto composite_indexes = [] consteval {
        constexpr auto count = std::meta::annotations_of_with_type(^^T, ^^composite_index).size();
        std::array<index_metadata, count> result{};
        std::size_t n = 0;
        for (auto attribute : std::meta::annotations_of_with_type(^^T, ^^composite_index)) {
            auto index = std::meta::extract<composite_index>(attribute);
            std::vector<std::size_t> positions;
            std::vector<index_order> orders;
            for (auto [name, order] : std::span(index.terms, index.size)) {
                auto it = std::ranges::find(columns, std::string_view(name.text), &column_metadata::name);
                if (it == columns.end())
                    throw "refql: unknown composite index column";
                auto position = static_cast<std::size_t>(it - columns.begin());
                if (std::ranges::contains(positions, position))
                    throw "refql: repeated composite index column";
                if (order < index_order::native || order > index_order::descending)
                    throw "refql: unknown composite index direction";
                positions.push_back(position);
                orders.push_back(order);
            }
            for (std::size_t i = 0; i < n; ++i) {
                if (!std::ranges::equal(positions, result[i].columns))
                    continue;
                // Native ASC and explicit ASC differ only in NULL placement.
                auto same_order = [&](std::size_t j) {
                    const auto previous = result[i].order(j);
                    return orders[j] == previous || (!columns[positions[j]].nullable
                        && orders[j] != index_order::descending && previous != index_order::descending);
                };
                if (std::ranges::all_of(std::views::iota(std::size_t{}, orders.size()), same_order))
                    throw "refql: duplicate composite index";
            }
            result[n++] = {std::define_static_array(positions), std::define_static_array(orders)};
        }
        return result;
    }();

    static constexpr table_metadata metadata{table_name, columns, key_index, composite_indexes};

    static constexpr auto names = [] consteval {
        std::array<std::string_view, members.size()> result{};
        for (std::size_t i = 0; i < columns.size(); ++i)
            result[i] = columns[i].name;
        return result;
    }();
};

template<class T, class Visitor>
constexpr void visit_columns(T& object, Visitor&& visit)
{
    using descriptor = entity_descriptor<std::remove_const_t<T>>;
    std::size_t i = 0;
    template for (constexpr auto field : descriptor::members)
        visit(descriptor::names[i++], object.[:field:]);
}

} // namespace refql

#endif // REFQL_ENTITY_H
