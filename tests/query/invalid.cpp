// Each function must be rejected independently by the compiler.
#include <refql/relationships.hpp>
#include <refql/tag.hpp>

struct item
{
    int id;
    [[=refql::transient{}]] std::string cache;
};

struct owner { int id; };

void transient_member() { (void)refql::field<^^item::cache>; }
void wrong_operand() { (void)(refql::field<^^item::id> >= "42"); }
void foreign_predicate() { (void)refql::select<item>().where(refql::field<^^owner::id> == 3); }
void foreign_sort() { (void)refql::select<item>().order_by(refql::field<^^owner::id>.ascending()); }
void nonnullable_member() { (void)refql::field<^^item::id>.is_null(); }

void dynamic_foreign_predicate()
{
    refql::dynamic_select<item>().where(refql::field<^^owner::id> >= 1);
}

void dynamic_foreign_order()
{
    auto sort = refql::dynamic_field<owner>::resolve("id").value();
    refql::dynamic_select<item>().order_by(sort.descending());
}

void dynamic_wrong_operand()
{
    refql::dynamic_select<item>().where(refql::field<^^item::id> == "one");
}

void incompatible_list()
{
    (void)refql::field<^^item::id>.in(std::vector<std::string>{"1"});
}

void nullable_list()
{
    (void)refql::field<^^item::id>.in(std::vector<std::optional<int>>{1, std::nullopt});
}

struct optional_item { std::optional<int> id; };
struct wrong_type { long id; };
struct wrong_name { int other; };
struct transient_output { std::string cache; };
struct duplicate_output { int id; [[=refql::column{"id"}]] int other; };

void empty_projection() { (void)refql::select<item>().project(); }
void duplicate_projection()
{
    auto id = refql::field<^^item::id>;
    (void)refql::select<item>().project(id, id);
}
void foreign_projection()
{
    (void)refql::dynamic_select<item>().project(refql::field<^^owner::id>);
}
void mismatched_type() { (void)refql::select<item>().project<wrong_type>(); }
void missing_field() { (void)refql::select<item>().project<wrong_name>(); }
void transient_projection() { (void)refql::select<item>().project<transient_output>(); }
void duplicated_name() { (void)refql::select<item>().project<duplicate_output>(); }
void nullable_to_required() { (void)refql::dynamic_select<optional_item>().project<item>(); }
void required_to_nullable() { (void)refql::select<item>().project<optional_item>(); }
void ambiguous_projection()
{
    (void)refql::select<duplicate_output>().project(refql::field<^^duplicate_output::id>);
}

void runtime_foreign_projection()
{
    auto foreign = refql::dynamic_field<owner>::resolve("id").value();
    (void)refql::select<item>().project(foreign);
}

void runtime_foreign_collection()
{
    std::vector<refql::dynamic_field<owner>> fields;
    (void)refql::dynamic_select<item>().project(fields);
}

void unchecked_projection()
{
    (void)refql::select<item>().project(std::vector<std::string>{"id"});
}

const refql::dynamic_row<item>& sample_row();
void foreign_row_member() { (void)sample_row().get<^^owner::id>(); }
void transient_row_member() { (void)sample_row().get<^^item::cache>(); }

void foreign_row_selector()
{
    auto foreign = refql::dynamic_field<owner>::resolve("id").value();
    (void)sample_row().get(foreign);
}

refql::dynamic_row<item> make_row();
void temporary_row_view() { (void)make_row().values(); }

struct first_role {};
struct second_role {};
constexpr auto first = refql::source<item, first_role>;
constexpr auto second = refql::source<item, second_role>;
constexpr auto first_id = first.column<^^item::id>();
constexpr auto second_id = second.column<^^item::id>();

void non_relationship() { (void)sizeof(refql::relationship<^^item::id>); }
void foreign_source_member() { (void)first.column<^^owner::id>(); }
void transient_source_member() { (void)first.column<^^item::cache>(); }
void wrong_role_filter() { (void)refql::select(first).where(second_id == 3); }
void wrong_role_sort() { (void)refql::select(first).order_by(second_id.descending()); }
void wrong_role_projection() { (void)refql::select(first).project(second_id); }
void mixed_roles() { (void)refql::select(first).where((first_id == 3) || (second_id == 4)); }
void duplicate_scoped_column() { (void)refql::select(first).project(first_id, refql::field<^^item::id>); }
void dynamic_role_filter() { refql::dynamic_select(first).where(second_id > 0); }
void dynamic_role_list() { refql::select(first).dynamic().where(second_id.in({1, 2})); }
void dynamic_role_sort() { refql::dynamic_select(first).order_by(second_id.ascending()); }
void dynamic_role_projection() { (void)refql::dynamic_select(first).project(second_id); }
void scoped_dynamic_mismatch()
{
    auto unqualified = refql::field<^^item::id>.in({1, 2});
    refql::dynamic_select(first).where(unqualified && second_id == 2);
}
void implicit_role_loss() { refql::dynamic_predicate<item> p = first_id > 0; }
void invalid_scoped_operand() { (void)refql::select(first).where(first_id >= "1"); }
void ambiguous_source_member()
{
    using scope = refql::query_scope<refql::source_info<item, first_role>,
                                     refql::source_info<item, second_role>>;
    (void)scope::resolve<^^item::id>();
}

struct employee
{
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^employee::id}]] std::optional<int> manager_id;
};

constexpr auto staff = refql::source<employee, refql::tag<>>;
constexpr auto manager = refql::source<employee, refql::tag<>>;
constexpr auto other = refql::source<employee, refql::tag<>>;
constexpr auto link_to_manager = staff.column<^^employee::manager_id>();
constexpr auto staff_id = staff.column<^^employee::id>();
constexpr auto manager_id = manager.column<^^employee::id>();
constexpr auto joined = refql::select(staff).left_join(manager, link_to_manager);

void join_without_fk() { (void)refql::select(staff).inner_join(manager, staff_id); }
void join_wrong_target() { (void)refql::select(staff).left_join(first, link_to_manager); }
void join_duplicate() { (void)joined.inner_join(manager, link_to_manager); }
void join_unrelated() { (void)refql::select(first).inner_join(staff, link_to_manager); }
void join_foreign_key_role()
{
    (void)refql::select(staff).inner_join(manager, other.column<^^employee::manager_id>());
}
void join_ambiguous_relationship()
{
    (void)refql::select(staff).left_join(manager, refql::relationship<^^employee::manager_id>{});
}
void join_ambiguous_reverse() { (void)joined.left_join(other, other.column<^^employee::manager_id>()); }
void join_bad_parent() { (void)joined.left_join(other, other.column<^^employee::manager_id>(), first); }
void join_ambiguous_predicate() { (void)joined.where(refql::field<^^employee::id> == 1); }
void join_ambiguous_projection() { (void)joined.project(refql::field<^^employee::id>); }
void join_ambiguous_order() { (void)joined.order_by(refql::field<^^employee::id>.ascending()); }
void join_duplicate_column() { (void)joined.project(staff_id, manager_id, manager_id); }
void join_outside_projection() { (void)joined.project(other.column<^^employee::id>()); }
void join_nested_foreign_role()
{
    (void)joined.where(staff_id > 0 && !(manager_id == 3 || other.column<^^employee::id>() == 1));
}
void join_required_null() { (void)joined.where(staff_id.is_null()); }
void join_inner_null()
{
    (void)refql::select(staff).inner_join(manager, link_to_manager).where(manager_id.is_null());
}
void join_dynamic_loss() { joined.dynamic().where(other.column<^^employee::id>() > 0); }
void join_implicit_named() { (void)joined.project<employee>(); }
void join_single_source_null() { (void)refql::dynamic_select(staff).where(staff_id.is_null()); }

struct staff_row
{
    int id;
    std::optional<int> manager;
    [[=refql::transient{}]] int scratch;
};

using refql::into;
void mapping_missing()
{
    (void)joined.project<staff_row>(into<^^staff_row::id>(staff_id));
}
void mapping_duplicate()
{
    (void)joined.project<staff_row>(into<^^staff_row::manager>(manager_id),
                                    into<^^staff_row::manager>(link_to_manager));
}
void mapping_transient() { (void)into<^^staff_row::scratch>(staff_id); }
void mapping_wrong_owner()
{
    (void)joined.project<staff_row>(into<^^item::id>(staff_id), into<^^staff_row::manager>(manager_id));
}
void mapping_required_null()
{
    (void)joined.project<item>(into<^^item::id>(manager_id));
}
void mapping_optional_required()
{
    (void)joined.project<optional_item>(into<^^optional_item::id>(staff_id));
}
void mapping_wrong_type()
{
    (void)joined.project<wrong_type>(into<^^wrong_type::id>(staff_id));
}
void mapping_outside()
{
    (void)joined.dynamic().project<item>(into<^^item::id>(other.column<^^employee::id>()));
}
void resolve_outside() { (void)joined.resolve(other, "id"); }
void ambiguous_join_list() { joined.dynamic().where(refql::field<^^employee::id>.in({1, 2})); }
void joined_wrong_operand() { joined.dynamic().where(manager_id == "string"); }
void joined_ambiguous_runtime() { joined.dynamic().where(refql::dynamic_field<employee>::resolve("id")->equal(1).value()); }
constexpr auto inner = refql::select(staff).inner_join(manager, link_to_manager);
void mismatched_dynamic_sort() { joined.dynamic().order_by(inner.resolve(staff, "id")->ascending()); }
void mismatched_dynamic_column() { (void)joined.project(inner.resolve(manager, "id").value()); }
void mismatched_dynamic_filter() { inner.dynamic().where(joined.resolve(manager, "id")->is_null().value()); }
using joined_row = decltype(joined.project(joined.resolve(manager, "id").value()))::value_type::row_type;
const joined_row& result_row();
void ambiguous_get() { (void)result_row().get<^^employee::id>(); }
void wrong_role_get() { (void)result_row().get(other.column<^^employee::id>()); }
void mismatched_dynamic_get() { (void)result_row().get(inner.resolve(manager, "id").value()); }

struct aggregate_inputs
{
    std::string label;
    bool enabled;
    std::vector<std::byte> data;
};

struct aggregate_report
{
    std::int64_t rows;
    int id;
};

void sum_string() { (void)refql::sum(refql::field<^^aggregate_inputs::label>); }
void avg_boolean() { (void)refql::avg(refql::field<^^aggregate_inputs::enabled>); }
void min_blob() { (void)refql::min(refql::field<^^aggregate_inputs::data>); }
void max_boolean() { (void)refql::max(refql::field<^^aggregate_inputs::enabled>); }
void count_predicate() { (void)refql::count(staff_id > 0); }
void nested_aggregate() { (void)refql::sum(refql::count()); }
void aggregate_in_where() { (void)joined.where(refql::count()); }
void aggregate_wrong_source() { (void)refql::select<item>().project(refql::count(staff_id)); }
void aggregate_wrong_role() { (void)joined.dynamic().project(refql::avg(other.column<^^employee::id>())); }
void aggregate_ambiguous() { (void)joined.project(refql::sum(refql::field<^^employee::id>)); }
void duplicate_aggregate() { (void)joined.project(refql::sum(manager_id), refql::sum(manager_id)); }
void duplicate_count() { (void)joined.project(refql::count(), refql::count()); }
void aggregate_with_bare_field() { (void)joined.project(staff_id, refql::count()); }
void aggregate_with_bare_sort() { (void)joined.order_by(staff_id.ascending()).project(refql::count()); }
void mapped_mixed_aggregate()
{
    (void)joined.dynamic().project<aggregate_report>(
        into<^^aggregate_report::rows>(refql::count()), into<^^aggregate_report::id>(staff_id));
}
void mapped_narrow_count()
{
    (void)joined.project<item>(into<^^item::id>(refql::count()));
}
void mapped_missing_optional()
{
    (void)joined.project<item>(into<^^item::id>(refql::min(staff_id)));
}
void mapped_narrow_sum()
{
    (void)joined.project<optional_item>(into<^^optional_item::id>(refql::sum(manager_id)));
}

const auto by_manager = joined.group_by(manager_id);
void empty_group() { (void)joined.group_by(); }
void duplicate_key() { (void)joined.group_by(manager_id, manager_id); }
void aggregate_key() { (void)joined.group_by(refql::count()); }
void outside_key() { (void)joined.group_by(other.column<^^employee::id>()); }
void ambiguous_key() { (void)joined.group_by(refql::field<^^employee::id>); }
void bare_projection() { (void)by_manager.project(staff_id, refql::count()); }
void bare_named() { (void)by_manager.project<item>(into<^^item::id>(staff_id)); }
void implicit_grouped_record() { (void)refql::select(staff).group_by(staff_id).project<employee>(); }
void bare_order() { (void)by_manager.order_by(staff_id.ascending()); }
void previous_bare_order() { (void)joined.order_by(staff_id.ascending()).group_by(manager_id); }
void wrong_aggregate_order() { (void)by_manager.order_by(refql::sum(other.column<^^employee::id>()).ascending()); }
void bare_having() { (void)by_manager.having(!(refql::count() > 0 || staff_id == 1)); }
void wrong_aggregate_having() { (void)by_manager.having(refql::max(other.column<^^employee::id>()) == 1); }
void wrong_count_operand() { (void)by_manager.having(refql::count() >= "two"); }
void null_count() { (void)by_manager.having(refql::count().is_null()); }
void comparison_in_where() { (void)joined.where(refql::count() > 0); }
void dynamic_aggregate_where() { joined.dynamic().where(staff_id > 1 && refql::avg(manager_id) > 2.0); }
void aggregate_order_without_keys() { (void)joined.order_by(refql::count().ascending()); }
void having_without_keys() { (void)joined.having(refql::count() > 0); }

const auto runtime_groups = joined.group_by(joined.resolve(manager, "id").value()).value();
void foreign_group_key() { (void)joined.group_by(refql::dynamic_field<item>::resolve("id").value()); }
void different_group_scope() { (void)joined.group_by(inner.resolve(manager, "id").value()); }
void mismatched_group_order() { (void)runtime_groups.order_by(inner.resolve(staff, "id")->ascending()); }
void mismatched_group_predicate()
{
    (void)runtime_groups.having(inner.resolve(manager, "id")->equal(1).value());
}
void runtime_group_wrong_type() { (void)runtime_groups.having(manager_id > "one"); }
void runtime_group_foreign_field() { (void)runtime_groups.having(other.column<^^employee::id>() > 0); }
void runtime_group_foreign_aggregate()
{
    (void)runtime_groups.project(refql::group_keys, refql::sum(other.column<^^employee::id>()));
}
void runtime_group_duplicate_aggregate()
{
    (void)runtime_groups.project(refql::group_keys, refql::count(), refql::count());
}
void runtime_group_bare_suffix() { (void)runtime_groups.project(refql::group_keys, staff_id); }
void runtime_group_implicit_record() { (void)runtime_groups.project<employee>(); }
void static_group_dynamic_keys() { (void)by_manager.project(refql::group_keys); }

struct mentorship
{
    [[=refql::foreign_key{^^employee::id}]] int mentor;
    [[=refql::foreign_key{^^employee::id}]] int apprentice;
};

void include_wrong_parent()
{
    (void)refql::select<item>().include(refql::to_many(refql::relationship_of<^^employee::manager_id>));
}

void include_ambiguous_path()
{
    (void)refql::select<employee>().include(refql::through<^^mentorship>);
}

void include_repeated_endpoint()
{
    (void)refql::through<^^mentorship::mentor, ^^mentorship::mentor>;
}

void include_wrong_cardinality()
{
    struct wrong { employee root; std::optional<employee> apprentices; };
    (void)refql::select<employee>().include(refql::through<^^mentorship::mentor, ^^mentorship::apprentice>)
        .project<wrong>();
}

constexpr auto reports = refql::to_many(refql::relationship_of<^^employee::manager_id>);

void projected_relationship_filter()
{
    (void)refql::select<employee>().where_has(reports.project(refql::field<^^employee::id>));
}

void limited_relationship_filter()
{
    (void)refql::select<employee>().where_missing(reports.limit(1));
}

void foreign_related_count()
{
    (void)refql::select<item>().project(refql::related_count(reports));
}

void invalid_relationship_threshold()
{
    (void)(refql::related_count(reports) > 2.5);
}

void wrong_nested_source()
{
    (void)refql::select<item>().project(2 * (refql::field<^^item::id> + refql::field<^^owner::id>));
}

void wrong_nested_domain()
{
    (void)((refql::field<^^item::id> + 1) * 2.5);
}

struct numeric_sample { double real; unsigned count; };
void fractional_remainder()
{
    (void)((refql::field<^^numeric_sample::real> * 2.0) % 1.0);
}
void unsigned_negation()
{
    (void)(-refql::field<^^numeric_sample::count>);
}

void foreign_runtime_number()
{
    auto x = refql::select<owner>().resolve_as<int>("id");
    (void)refql::dynamic_select<item>().project(*x + 1);
}

void incompatible_coalesce()
{
    (void)refql::coalesce(refql::field<^^item::id>, "bad");
}

void incompatible_case()
{
    auto id = refql::field<^^item::id>;
    (void)refql::case_when(id > 0, id).otherwise("bad");
}

void invalid_text_function()
{
    (void)refql::lower(refql::field<^^item::id>);
}

void invalid_numeric_cast()
{
    (void)refql::cast<bool>(refql::field<^^item::id>);
}

void foreign_scalar_filter()
{
    (void)refql::select<item>().where(refql::abs(refql::field<^^owner::id>) > 0);
}

void foreign_scalar_order()
{
    refql::dynamic_select<item>().order_by((refql::field<^^owner::id> + 1).ascending());
}

void foreign_computed_key()
{
    (void)refql::select<item>().group_by(refql::field<^^owner::id> + 1);
}

void computed_group_bare_field()
{
    auto id = refql::field<^^item::id>;
    (void)refql::select<item>().group_by(id % 2).project(id);
}

void computed_where_aggregate()
{
    (void)refql::dynamic_select<item>().where(refql::sum(refql::field<^^item::id> + 1) > 2);
}

void filtered_wrong_source()
{
    (void)refql::select<item>().project(refql::count().filter(refql::field<^^owner::id> > 0));
}

void nested_computed_aggregate()
{
    (void)refql::sum(refql::sum(refql::field<^^item::id> + 1));
}

void filtered_distinct_window()
{
    auto id = refql::field<^^item::id>;
    (void)refql::count_distinct(id).filter(id > 0).over(refql::window());
}

void computed_window_wrong_source()
{
    auto w = refql::window().partition_by(refql::field<^^owner::id> % 2);
    (void)refql::select<item>().project(refql::rank().over(w));
}

struct stock
{
    [[=refql::primary_key{}]] int id;
    int units;
    std::optional<int> adjustment;
};

void foreign_assignment_expression()
{
    (void)refql::update<stock>().set(refql::field<^^stock::units>, refql::field<^^item::id> + 1);
}

void nullable_assignment_expression()
{
    (void)refql::update<stock>().set(refql::field<^^stock::units>, refql::field<^^stock::adjustment> + 1);
}

void wrong_assignment_domain()
{
    (void)refql::dynamic_update<stock>().set(refql::field<^^stock::units>, refql::cast<double>(refql::field<^^stock::units>));
}

void aggregate_returning()
{
    (void)refql::erase<stock>().all_rows().returning(refql::sum(refql::field<^^stock::units> + 1));
}

void window_returning()
{
    (void)refql::insert(stock{}).returning(refql::rank().over(refql::window()));
}

void foreign_returning_expression()
{
    (void)refql::insert(stock{}).returning(refql::field<^^item::id> + 1);
}

void wrong_correlation_domain()
{
    (void)refql::where_exists(refql::select<stock>(), refql::select<item>(),
        refql::cast<double>(refql::field<^^stock::id>), refql::field<^^item::id> + 1);
}

void foreign_in_expression()
{
    (void)refql::where_in(refql::select<stock>(), refql::field<^^item::id> + 1,
        refql::select<item>().project(refql::field<^^item::id>));
}

constexpr auto stock_units = refql::field<^^stock::units>;
constexpr auto proposed_units = refql::excluded(stock_units);

void excluded_select() { (void)refql::select<stock>().project(proposed_units); }
void excluded_update() { (void)refql::update<stock>().set(stock_units, stock_units + proposed_units); }
void excluded_returning() { (void)refql::upsert(stock{}).returning(proposed_units); }
void excluded_insert() { (void)refql::insert(stock{}).where(proposed_units > 0); }
void excluded_target() { (void)refql::upsert(stock{}).set(proposed_units, 1); }
void nullable_upsert()
{
    (void)refql::upsert(stock{}).set(stock_units, refql::excluded(refql::field<^^stock::adjustment>));
}
void foreign_upsert() { (void)refql::upsert(stock{}).where(refql::excluded(refql::field<^^item::id>) > 0); }
void wrong_upsert_type() { (void)refql::upsert(stock{}).set(stock_units, "invalid"); }
void upsert_primary_key() { (void)refql::upsert(stock{}).set(refql::field<^^stock::id>, 1); }
