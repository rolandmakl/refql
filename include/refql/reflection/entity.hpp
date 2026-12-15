#pragma once

#include <array>
#include <meta>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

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
struct column { detail::identifier name; };
struct primary_key { bool generated = false; };
struct unique {};
struct indexed {};
struct not_null {};
struct transient {};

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
        || annotation<not_null>(entity) || annotation<foreign_key>(entity);
}

template<reflected_record T>
consteval auto persisted_members()
{
    if (has_column_attributes(^^T) || annotation<transient>(^^T))
        throw "refql: field annotation on a record type";

    constexpr auto context = std::meta::access_context::unchecked();
    for (auto member : std::meta::members_of(^^T, context)) {
        if (std::meta::is_variable(member) && (has_column_attributes(member)
            || annotation<transient>(member) || annotation<table>(member)))
            throw "refql: annotation on a static data member";
    }

    std::vector<std::meta::info> members;
    for (auto field : record_descriptor<T>::members) {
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

template<class T>
struct key_value { using type = T; };

template<class T>
struct key_value<std::optional<T>> { using type = T; };

template<std::meta::info Field>
consteval std::optional<reference_metadata> describe_reference()
{
    constexpr auto fk = annotation<foreign_key>(Field);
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
        static_assert(annotation<primary_key>(target) || annotation<unique>(target),
                      "refql: foreign key target must be primary or unique");
        static_assert(std::same_as<typename key_value<source_type>::type,
                                   typename key_value<target_type>::type>,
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

        return reference_metadata{table_name_of(parent), column_name_of(target), fk->on_delete, fk->on_update};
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
        .reference = describe_reference<Field>()
    };
}

} // namespace detail

// Relational view of a record. The raw record_descriptor still sees every field.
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

    static constexpr table_metadata metadata{table_name, columns, key_index};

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
