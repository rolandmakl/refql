// Each function must be rejected independently by the compiler.
#include <refql/query.hpp>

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
