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
