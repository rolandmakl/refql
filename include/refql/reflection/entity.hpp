#ifndef REFQL_ENTITY_H
#define REFQL_ENTITY_H

#include <refql/decimal.hpp>
#include <refql/json.hpp>

#include <algorithm>
#include <chrono>
#include <string>
#include <utility>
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
struct default_value
{
    std::meta::info literal{};
    const char* text{};

    template<class V> requires (std::is_arithmetic_v<V> || detail::decimal_value<V>)
    consteval explicit default_value(V value) : literal(std::meta::reflect_constant(value)) {}

    template<std::size_t N>
    consteval explicit default_value(const char (&value)[N])
    {
        std::string_view input(value, N - 1);
        if (input.contains('\0') || value[N - 1]) throw "refql: invalid default text";
        text = std::define_static_string(input);
    }
};

enum class clock_value { current_date, current_time, current_timestamp };
inline constexpr auto current_date = clock_value::current_date;
inline constexpr auto current_time = clock_value::current_time;
inline constexpr auto current_timestamp = clock_value::current_timestamp;
struct default_expression { clock_value value; };

struct generated_column
{
    std::meta::info expression;
    generation_storage storage;

    consteval explicit generated_column(auto formula, generation_storage mode = generation_storage::stored)
        : expression(std::meta::reflect_constant(formula)), storage(mode) {}
};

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

struct composite_primary_key
{
    const detail::identifier* names;
    std::size_t size;

    template<class... Names>
    consteval composite_primary_key(const Names&... fields)
        : names(std::define_static_array(std::array<detail::identifier, sizeof...(Names)>{
              detail::identifier{fields}...}).data()), size(sizeof...(Names))
    {
        static_assert(sizeof...(Names) >= 2, "refql: a composite key needs at least two columns");
    }
};

struct composite_unique : composite_primary_key
{
    using composite_primary_key::composite_primary_key;
};

struct link
{
    detail::identifier name;
    std::meta::info target;
};

struct composite_foreign_key
{
    const link* links;
    std::size_t size;
    referential_action deletion = referential_action::none;
    referential_action update = referential_action::none;

    template<class... Links>
    consteval composite_foreign_key(Links... fields)
        : links(std::define_static_array(std::array<link, sizeof...(Links)>{fields...}).data()),
          size(sizeof...(Links))
    {
        static_assert(sizeof...(Links) >= 2, "refql: a composite reference needs at least two columns");
    }

    consteval auto on_delete(referential_action action) const
    {
        auto copy = *this;
        copy.deletion = action;
        return copy;
    }

    consteval auto on_update(referential_action action) const
    {
        auto copy = *this;
        copy.update = action;
        return copy;
    }
};

struct composite_references
{
    composite_foreign_key relation;

    template<class... Links>
    consteval composite_references(Links... fields) : relation(fields...) {}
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

consteval bool has_default(std::meta::info field)
{
    return annotation<default_value>(field) || annotation<default_expression>(field);
}

consteval bool has_column_attributes(std::meta::info entity)
{
    return annotation<column>(entity) || annotation<primary_key>(entity)
        || annotation<unique>(entity) || annotation<indexed>(entity)
        || annotation<not_null>(entity) || annotation<foreign_key>(entity)
        || annotation<references>(entity) || has_default(entity) || annotation<generated_column>(entity);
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

consteval bool has_constraints(std::meta::info entity)
{
    return annotation<composite_primary_key>(entity)
        || !std::meta::annotations_of_with_type(entity, ^^composite_unique).empty()
        || !std::meta::annotations_of_with_type(entity, ^^composite_foreign_key).empty();
}

consteval bool has_groups(std::meta::info entity)
{
    return has_constraints(entity)
        || !std::meta::annotations_of_with_type(entity, ^^composite_references).empty();
}

template<reflected_record T>
consteval auto persisted_members()
{
    if (has_column_attributes(^^T) || annotation<transient>(^^T))
        throw "refql: field annotation on a record type";

    const bool view = annotation<sql_view>(^^T).has_value();
    if (view && (has_constraints(^^T) || annotation<table>(^^T)
        || !std::meta::annotations_of_with_type(^^T, ^^composite_index).empty()))
        throw "refql: SQL view cannot declare a table or index";

    constexpr auto context = std::meta::access_context::unchecked();
    for (auto member : std::meta::members_of(^^T, context)) {
        if (std::meta::is_variable(member) && (has_groups(member) || has_column_attributes(member)
            || annotation<transient>(member) || annotation<table>(member) || annotation<sql_view>(member)
            || !std::meta::annotations_of_with_type(member, ^^composite_index).empty()))
            throw "refql: annotation on a static data member";
    }

    std::vector<std::meta::info> members;
    for (auto field : record_descriptor<T>::members) {
        if (has_groups(field))
            throw "refql: composite constraints belong on the record type";
        if (!std::meta::annotations_of_with_type(field, ^^composite_index).empty())
            throw "refql: composite index belongs on the record type";
        if (view && (has_default(field) || annotation<generated_column>(field) || annotation<foreign_key>(field) || annotation<primary_key>(field)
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
            if (!is_optional<source_type> && (action == referential_action::set_null
                                             || (action == referential_action::set_default && !has_default(Field))))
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
    constexpr auto literal = annotation<default_value>(Field);
    constexpr auto clock = annotation<default_expression>(Field);
    constexpr auto formula = annotation<generated_column>(Field);
    static_assert(int(bool(literal)) + int(bool(clock)) + int(bool(formula)) + int(key) <= 1,
                  "refql: conflicting key, default or generation policies");
    using V = typename unwrap_optional<type>::type;
    if constexpr (literal.has_value()) {
        if constexpr (literal->text != nullptr) {
            static_assert(std::same_as<V, std::string>, "refql: text default requires a string");
        } else {
            constexpr auto value = [:literal->literal:];
            using U = std::remove_cv_t<decltype(value)>;
            if constexpr (integer_value<V> && integer_value<U>)
                static_assert(std::in_range<V>(value), "refql: default out of range");
            else
                static_assert(std::same_as<U, V>, "refql: incompatible default type");
        }
    }
    if constexpr (clock.has_value()) {
        static_assert(clock->value >= current_date && clock->value <= current_timestamp);
        static_assert(std::same_as<V, std::string> ||
                      (std::same_as<V, std::chrono::sys_seconds> && clock->value == current_timestamp),
                      "refql: incompatible clock default");
    }
    if constexpr (formula.has_value())
        static_assert(formula->storage == generation_storage::stored || formula->storage == generation_storage::virtual_);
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
        .integer = integer_value<typename unwrap_optional<type>::type>,
        .write = generated ? column_write::identity : formula ? column_write::generated :
                 literal || clock ? column_write::defaulted : column_write::ordinary,
        .document = [] {
            using value = typename unwrap_optional<type>::type;
            if constexpr (owning_document<value>) return value::binary ? document_storage::binary : document_storage::text;
            else return document_storage::none;
        }()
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

    static consteval auto position(std::string_view name)
    {
        for (std::size_t i = 0; i < members.size(); ++i)
            if (detail::column_name_of(members[i]) == name)
                return i;
        throw "refql: unknown composite key column";
    }

    static consteval auto resolve_key(const auto& group)
    {
        std::vector<std::size_t> indices;
        for (auto name : std::span(group.names, group.size)) {
            auto i = position(name.text);
            if (std::ranges::contains(indices, i))
                throw "refql: repeated composite key column";
            indices.push_back(i);
        }
        return std::define_static_array(indices);
    }

    static constexpr auto key_columns = [] consteval {
        if (auto key = detail::annotation<composite_primary_key>(^^T))
            return resolve_key(*key);
        std::vector<std::size_t> indices;
        for (std::size_t i = 0; i < members.size(); ++i)
            if (detail::annotation<primary_key>(members[i]))
                indices.push_back(i);
        return std::define_static_array(indices);
    }();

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
        if (key_columns.size() > 1) {
            if (has_key)
                throw "refql: conflicting primary key declarations";
            for (auto j : key_columns) {
                if (result[j].nullable)
                    throw "refql: primary key cannot be optional";
                if (result[j].write != column_write::ordinary)
                    throw "refql: composite key cannot have a default or formula";
                result[j].primary_key = true;
            }
        }
        return result;
    }();

    static constexpr std::size_t key_index = key_columns.empty() ? columns.size() : key_columns.front();

    static constexpr auto unique_keys = [] consteval {
        constexpr auto count = std::meta::annotations_of_with_type(^^T, ^^composite_unique).size();
        std::array<key_metadata, count> result{};
        std::size_t n = 0;
        for (auto a : std::meta::annotations_of_with_type(^^T, ^^composite_unique)) {
            auto indices = resolve_key(std::meta::extract<composite_unique>(a));
            if (std::ranges::equal(indices, key_columns))
                throw "refql: primary key already implies unique";
            for (std::size_t i = 0; i < n; ++i)
                if (std::ranges::equal(indices, result[i].columns))
                    throw "refql: duplicate unique constraint";
            result[n++] = {indices};
        }
        return result;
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

    static constexpr auto value_types = [] consteval {
        std::array<std::meta::info, members.size()> result{};
        std::size_t i = 0;
        template for (constexpr auto field : members) {
            using raw = [:std::meta::type_of(field):];
            using value = typename detail::unwrap_optional<raw>::type;
            result[i++] = std::meta::dealias(^^value);
        }
        return result;
    }();

    template<composite_foreign_key Group, bool Logical>
    static consteval relationship_metadata describe_group()
    {
        constexpr auto parent = std::meta::parent_of(Group.links[0].target);
        using owner = [:parent:];
        using target = entity_descriptor<owner>;
        static_assert(Logical || !detail::annotation<sql_view>(parent), "refql: foreign key cannot target a view");
        std::vector<std::size_t> local, remote;
        std::vector<const char*> names;
        for (auto part : std::span(Group.links, Group.size)) {
            if (!std::meta::is_nonstatic_data_member(part.target) || std::meta::parent_of(part.target) != parent
                || detail::annotation<transient>(part.target))
                throw "refql: expected persisted members of one target";
            auto i = position(part.name.text);
            auto j = target::position(detail::column_name_of(part.target));
            if (std::ranges::contains(local, i) || std::ranges::contains(remote, j))
                throw "refql: repeated relationship column";
            if (value_types[i] != target::value_types[j])
                throw "refql: incompatible foreign key types";
            for (auto action : {Group.deletion, Group.update}) {
                if (action < referential_action::none || action > referential_action::set_default)
                    throw "refql: unknown referential action";
                if (!columns[i].nullable && (action == referential_action::set_null
                                             || (action == referential_action::set_default && columns[i].write != column_write::defaulted)))
                    throw "refql: SET NULL or SET DEFAULT requires optional foreign keys";
            }
            local.push_back(i);
            remote.push_back(j);
            names.push_back(std::define_static_string(target::columns[j].name));
        }
        if (!Logical && !std::ranges::equal(remote, target::key_columns)
            && !std::ranges::any_of(target::unique_keys, [&](auto key) {
                return std::ranges::equal(remote, key.columns);
            }))
            throw "refql: foreign key must target a complete primary or unique key";
        return {std::define_static_array(local), target::table_name, std::define_static_array(names),
                Group.deletion, Group.update, Logical};
    }

    static constexpr auto relationships = [] consteval {
        static constexpr auto physical = std::define_static_array(std::meta::annotations_of_with_type(^^T, ^^composite_foreign_key));
        static constexpr auto logical = std::define_static_array(std::meta::annotations_of_with_type(^^T, ^^composite_references));
        std::array<relationship_metadata, physical.size() + logical.size()> result{};
        std::size_t i = 0;
        template for (constexpr auto a : physical)
            result[i++] = describe_group<std::meta::extract<composite_foreign_key>(a), false>();
        template for (constexpr auto a : logical)
            result[i++] = describe_group<std::meta::extract<composite_references>(a).relation, true>();
        for (std::size_t j = 0; j < i; ++j)
            for (std::size_t k = 0; k < j; ++k)
                if (std::ranges::equal(result[j].columns, result[k].columns))
                    throw "refql: ambiguous relationship on the same columns";
        return result;
    }();

    static constexpr table_metadata metadata{table_name, columns, key_index, composite_indexes,
                                             key_columns, unique_keys, relationships};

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
