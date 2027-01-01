// Compiled only by the negative test, which checks the individual diagnostics.
#include <refql/sqlite/schema.hpp>

struct duplicate
{
    int id;
    [[=refql::column{"ID"}]] int other;
};

struct conflict
{
    [[=refql::transient{}, =refql::unique{}]] int local;
    int data;
};

struct nullable_key
{
    [[=refql::primary_key{}]] std::optional<int> id;
};

struct required_optional
{
    [[=refql::not_null{}]] std::optional<int> data;
};

struct multiple_keys
{
    [[=refql::primary_key{}]] int a;
    [[=refql::primary_key{}]] int b;
};

struct misplaced
{
    [[=refql::table{"oops"}]] int data;
};

struct repeated
{
    [[=refql::column{"a"}, =refql::column{"b"}]] int id;
};

struct no_columns
{
    [[=refql::transient{}]] int cache;
};

struct static_field
{
    [[=refql::indexed{}]] static int data;
    int id;
};

struct [[=refql::table{"SQLite_forbidden"}]] reserved_name
{
    int id;
};

struct empty_name
{
    [[=refql::column{""}]] int data;
};

void instantiate_invalid_schemas()
{
    using namespace refql::sqlite;
    (void)schema_sql<duplicate>();
    (void)schema_sql<conflict>();
    (void)schema_sql<nullable_key>();
    (void)schema_sql<required_optional>();
    (void)schema_sql<multiple_keys>();
    (void)schema_sql<misplaced>();
    (void)schema_sql<repeated>();
    (void)schema_sql<no_columns>();
    (void)schema_sql<static_field>();
    (void)schema_sql<reserved_name>();
    (void)schema_sql<empty_name>();
}

struct parent
{
    [[=refql::primary_key{}]] int id;
    std::string name;
    [[=refql::transient{}]] int cache;
};

struct wrong_type { [[=refql::foreign_key{^^parent::id}]] std::string id; };
struct not_unique { [[=refql::foreign_key{^^parent::name}]] std::string name; };
struct not_persisted { [[=refql::foreign_key{^^parent::cache}]] int cache; };
struct not_member { [[=refql::foreign_key{^^int}]] int id; };
struct not_nullable {
    [[=refql::foreign_key{^^parent::id, refql::referential_action::set_null}]] int id;
};

void invalid_references()
{
    using namespace refql::sqlite;
    (void)schema_sql<wrong_type>();
    (void)schema_sql<not_unique>();
    (void)schema_sql<not_persisted>();
    (void)schema_sql<not_member>();
    (void)schema_sql<not_nullable>();
}

struct generated_string
{
    [[=refql::primary_key{.generated = true}]] std::string id;
};

void invalid_generation()
{
    (void)refql::sqlite::schema_sql<generated_string>();
}

struct [[=refql::composite_index{"a"}]] short_index { int a; };
struct [[=refql::composite_index{"a", "b"}]] missing_field {
    int a;
    [[=refql::transient{}]] int b;
};
struct [[=refql::composite_index{refql::desc("a"), refql::asc("a")}]] duplicate_field { int a; };
struct [[=refql::composite_index{"a", "b"}, =refql::composite_index{refql::asc("a"), "b"}]]
    duplicate_index { int a, b; };
struct misplaced_index { [[=refql::composite_index{"a", "b"}]] int a; int b; };

void invalid_indexes()
{
    using refql::sqlite::schema_sql;
    (void)schema_sql<missing_field>();
    (void)schema_sql<duplicate_field>();
    (void)schema_sql<duplicate_index>();
    (void)schema_sql<misplaced_index>();
}

struct [[=refql::table{"base"}, =refql::sql_view{"v"}]] conflicting_relation { int id; };
struct [[=refql::sql_view{"v"}]] constrained_view { [[=refql::primary_key{}]] int id; };
struct duplicate_link {
    [[=refql::references{^^parent::id}, =refql::foreign_key{^^parent::id}]] int parent_id;
};

void invalid_views()
{
    (void)refql::sql_name_of(^^parent::cache);
    (void)refql::entity_descriptor<conflicting_relation>::columns;
    (void)refql::entity_descriptor<constrained_view>::columns;
    (void)refql::entity_descriptor<duplicate_link>::columns;
}

struct [[=refql::composite_primary_key{"a", "missing"}]] missing_part { int a, b; };
struct [[=refql::composite_primary_key{"a", "b"}]] nullable_part { int a; std::optional<int> b; };
struct [[=refql::composite_primary_key{"a", "b"}]] conflicting_key {
    [[=refql::primary_key{.generated = true}]] std::int64_t a;
    int b;
};
struct [[=refql::composite_unique{"a", "a"}]] repeated_part { int a; };
struct [[=refql::composite_unique{"a", "b"}, =refql::composite_unique{"a", "b"}]] duplicate_group { int a, b; };
struct [[=refql::composite_primary_key{"a", "b", "c"}]] triple { int a, b, c; };
struct [[=refql::composite_foreign_key{refql::link{"a", ^^triple::a}, refql::link{"b", ^^triple::b}}]]
    incomplete_reference { int a, b; };
struct [[=refql::composite_foreign_key{refql::link{"a", ^^triple::a}, refql::link{"b", ^^parent::id}}]]
    mixed_target { int a, b; };
struct [[=refql::composite_foreign_key{refql::link{"a", ^^triple::a}, refql::link{"b", ^^triple::b},
    refql::link{"c", ^^triple::c}}.on_update(refql::referential_action::set_null)]]
    invalid_action { std::optional<int> a, b; int c; };

void invalid_groups()
{
    (void)refql::entity_descriptor<missing_part>::metadata;
    (void)refql::entity_descriptor<nullable_part>::metadata;
    (void)refql::entity_descriptor<conflicting_key>::metadata;
    (void)refql::entity_descriptor<repeated_part>::metadata;
    (void)refql::entity_descriptor<duplicate_group>::metadata;
    (void)refql::entity_descriptor<incomplete_reference>::metadata;
    (void)refql::entity_descriptor<mixed_target>::metadata;
    (void)refql::entity_descriptor<invalid_action>::metadata;
}

struct key_default { [[=refql::primary_key{}, =refql::default_value{1}]] int id; };
struct out_of_range { [[=refql::default_value{90000}]] std::int16_t qty; };
struct wrong_text { [[=refql::default_value{"10"}]] int qty; };
struct wrong_clock { [[=refql::default_expression{refql::current_date}]] int time; };
struct wrong_formula {
    int price;
    [[=refql::generated_column{refql::field<^^wrong_formula::price> * 2}]] std::string total;
};
struct nullable_formula {
    std::optional<int> price;
    [[=refql::generated_column{refql::field<^^nullable_formula::price> * 2}]] int total;
};
struct foreign_formula {
    int price;
    [[=refql::generated_column{refql::field<^^wrong_formula::price> * 2}]] int total;
};

void invalid_defaults()
{
    (void)refql::entity_descriptor<key_default>::metadata;
    (void)refql::entity_descriptor<out_of_range>::metadata;
    (void)refql::entity_descriptor<wrong_text>::metadata;
    (void)refql::entity_descriptor<wrong_clock>::metadata;
    (void)refql::sqlite::schema_sql<wrong_formula>();
    (void)refql::sqlite::schema_sql<nullable_formula>();
    (void)refql::sqlite::schema_sql<foreign_formula>();
}

struct invalid_check { int id; };
consteval auto schema_of(std::type_identity<invalid_check>)
{
    return refql::schema{refql::check{"number", refql::field<^^invalid_check::id>}};
}

struct invalid_index { int id; };
consteval auto schema_of(std::type_identity<invalid_index>)
{
    return refql::schema{refql::index{"foreign", refql::field<^^invalid_check::id>}};
}

void invalid_objects()
{
    (void)refql::sqlite::schema_sql<invalid_check>();
    (void)refql::sqlite::schema_sql<invalid_index>();
}

struct invalid_clock { std::chrono::sys_seconds created; };
consteval auto schema_of(std::type_identity<invalid_clock>)
{
    return refql::schema{refql::index{"current_time_key", refql::now()}};
}
void invalid_temporal()
{
    (void)refql::sqlite::schema_sql<invalid_clock>();
}
