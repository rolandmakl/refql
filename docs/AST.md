# SQL expression trees

Use the M27 parser to inspect a column default or a generated expression, find
the columns it reads, and compare it with a formula in your application.
Parsing, resolution, comparison and rendering are local operations. Only
`refql::inspect_expressions` reads the database.

## Start with a single expression

The driver headers work in C++20. Choose the parser for the source database
because precedence, quoting and accepted syntax differ.

```cpp
#include <refql/sql/ast.hpp>
#include <refql/sqlite/parser.hpp>

namespace ast = refql::sql::ast;
namespace driver = refql::sqlite;

auto parse_total()
{
    return driver::parse_expression("qty * price - coalesce(discount, 0)");
}

inline constexpr auto product = ast::make_static_tree<[] {
    return driver::parse_expression("qty * price");
}>();
static_assert(product.size() == 3);
```

For PostgreSQL include `<refql/postgres/parser.hpp>` and use
`namespace driver = refql::postgres;`. No connection is needed.

- A successful `ast::parse_result` contains an owning `ast::tree`. Its source
  includes the original spelling, comments and spacing. A syntax error owns
  its message, expected token, bounded excerpt and byte range.
- `tree.root()` gives an `ast::id` local to this tree. Use `tree.node(id)`,
  `tree.children(range)` and `tree.text(text_id)` to read it. Children precede
  their parent. `ast::visit(tree, id, visitor)` dispatches on the node variant.
  `ast::visit_preorder` and `ast::visit_postorder` pass an ID and a node.
- An `ast::tree_view`, returned spans, references and string views borrow from
  the owner. Discard them before moving, replacing or destroying the owner.
  Copies own independent storage. Concurrent read-only traversal is fine.
- During constant evaluation the parser can use temporary vectors.
  `make_static_tree` calls its deterministic factory twice to size and fill
  fixed arrays. A failed parse prevents creation of a constant tree.
  At runtime, inspect `result.error()` or use `ast::format(result.error())`.

## Compare a formula with the database

Suppose an application created this table with its own migration.

```sql
CREATE TABLE ast_stock (
    qty INTEGER NOT NULL,
    price INTEGER NOT NULL,
    discount INTEGER,
    total INTEGER GENERATED ALWAYS AS (qty * price - coalesce(discount, 0)) STORED
);
```

The C++26 mapping layer supplies the persisted names and driver types.
Include the relevant mapping umbrella, such as `<refql/sqlite.hpp>`, in
addition to the parser and the following header.

```cpp
#include <refql/reflection/expression.hpp>

struct ast_stock {
    int qty;
    int price;
    std::optional<int> discount;
    int total;
};

auto check_total(driver::connection& db)
{
    auto input = refql::make_expression_tree<ast_stock>(
        refql::field<^^ast_stock::qty> * refql::field<^^ast_stock::price>
        - refql::coalesce(refql::field<^^ast_stock::discount>, 0));
    auto table = describe_table(db, std::type_identity<ast_stock>{});
    ast::resolution_options use{ast::context::generated_column, "total"};
    auto expected = driver::resolve_expression(input, table, use);
    if (!expected) return ast::format(expected.error());

    auto rows = refql::inspect_expressions<ast_stock>(db);
    if (!rows) return rows.error().message;
    for (const auto& row : *rows) {
        if (row.column != "total" || row.context != use.context) continue;
        if (!row.expression) return ast::format(row.expression.error());
        auto actual = driver::resolve_expression(*row.expression, table, use);
        if (!actual) return ast::format(actual.error());
        return ast::format(ast::compare(*expected, *actual));
    }
    return std::string("missing generated column total");
}
```

A driver-only consumer can supply a `driver::table_definition` and call
`refql::inspect_expressions(db, "ast_stock")`. The table name is bound as a
value. The ADL hook returns definitions in column order. SQLite reads
`main.sqlite_schema` and `pragma_table_xinfo`, scanning balanced delimiters
in DDL for virtual and stored formulas. PostgreSQL uses `pg_get_expr` on
`pg_attrdef` in the connection's configured schema and skips identity columns.
A missing table is an operation error. An unsupported formula carries its
own parse diagnostic, so other defaults and formulas remain available.
Inspection never evaluates a formula.

The reflection bridge builds nodes directly. Unqualified fields must belong
to the same reflected table. Arithmetic, comparisons, NULL tests, Boolean
composition, CASE, casts and selected scalar functions can contain literal
schema constants. The bridge owns a snapshot of those values. Use only
intentional schema constants here. Ordinary queries keep binding their
runtime operands, including dynamic field selections, without entering
this path. A non-finite floating point constant or embedded NUL in text
throws `std::invalid_argument`. Oversized trees throw `std::length_error`.

For persistent compile-time metadata, use a factory whose entire body is
constant evaluable. Arithmetic on reflected fields works here. Some M25
functions and floating point conversions require runtime construction.

```cpp
inline constexpr auto subtotal = refql::describe_expression<ast_stock, [] {
    return refql::field<^^ast_stock::qty> * refql::field<^^ast_stock::price>;
}>();
```

[Defaults and generated columns](DEFAULTS.md) use these trees for DDL and
explicit catalog validation. Generated expressions may only reference
ordinary or identity columns of the same table. The SQLite schema uses
native operators independently of checked query arithmetic.
[CHECK constraints and named indexes](CONSTRAINTS.md) reuse these trees
for predicates and key terms. `schema_expr` carries a fixed schema
expression into a query with the correct source qualification.

## Choosing a comparison

| API or mode | What counts as equal |
| --- | --- |
| `a == b`, `ast::compare(a, b)` on syntax trees, or `structural` | Same operations, ordered children and token spellings. Spacing, comments between tokens, redundant grouping and source positions are ignored. |
| `normalized` on resolved trees, the default | Same resolved names, supported type aliases, canonical function names, integer spellings, inferred types and nullability. |
| `compatible` | Also permits a proven identity cast on a PostgreSQL column for eligible types. Index contexts always retain casts. |

Compare trees against the same table contract. Resolution owns the syntax and
metadata it needs. `dependencies()` lists distinct persisted column indices
in first-use order. `type(id)` gives the inferred SQL type and possible
nullability. Analysis checks the selected context, including default column
references, a generated column's direct self-reference when supplied,
and Boolean predicate requirements. It does not analyze dependency cycles
across a whole table or model every database coercion and overload.

`ast::compare` reports `equivalent`, `different` or `indeterminate`.
Differences include the kind, zero-based child path from the root, source
ranges and excerpts. `ast::equivalent` returns true only for equivalence.
Unrecognized standalone functions yield incomplete resolution. Comparing
incomplete trees or different engines semantically is indeterminate.
The comparator preserves operand order, casts with observable effects,
NULL behavior and literal kinds. It never evaluates expressions to prove
algebraic identities.

## Limits and rendering

The grammar covers one scalar expression, including arithmetic, comparisons,
AND/OR/NOT, IS NULL, BETWEEN, IN lists, calls, CAST, CASE, literals and
current date/time keywords. SQLite also accepts bracket and backtick
identifiers, hex blobs and empty IN lists. PostgreSQL accepts nested block
comments and postfix casts. Statements, qualified references, subqueries,
parameters, collations, window clauses and arbitrary operators are outside
this subset. Backend catalog rewrites can introduce unsupported syntax.

The default `ast::parse_options::limits` allow 1 MiB, 65,536 tokens, 65,536
nodes and depth 128. Parsing caps depth at 256 even if requested higher.
Depth checks cover both syntactic nesting and tree height. SQLite applies
the byte and token limits to its DDL scan as well.

Use `ast::format(tree)` for diagnostics. For SQL, use
`driver::render_expression(resolved)` with the appropriate resolution
context. Rendering requires complete resolution for that backend. It
quotes persisted identifiers, checks literal spellings and restricts
functions and cast targets. This produces native SQL with database
arithmetic semantics. Refql's M25 checked runtime arithmetic functions do
not participate. Database permissions, extension availability, column
constraints and engine-specific validity still apply. Keep untrusted values
in bound query parameters.

See the [driver tests](../tests/sql/backend.cpp), [reflection tests](../tests/sql/reflection.cpp)
and [measurements](BENCHMARKS.md#m27-sql-expression-trees).

## Generated statements

A generated query uses the semantic nodes in
[`<refql/sql/ast/statement.hpp>`](../include/refql/sql/ast/statement.hpp).
They describe field identities, operations, checked C++ domains and parameter
positions. The syntax tree above keeps SQL spelling and source locations for
inspection. The query path never parses user values or formats them into SQL.

### Layout and ownership

- An `ast::select_statement` borrows contiguous ranges for sources, joins,
  projections, grouping, windows and ordering. The source and field
  coordinates of an `ast::column_id` select symbols in the reflected table.
  That table supplies persistent names, column nullability, keys and indexes.
  Join kinds retain the information about nullable sides of outer joins.
- WHERE and HAVING each have a predicate tree. Every computed projection,
  including a single addition, links to an `ast::scalar_view` by index.
  A projection can also link to a window specification or correlated count.
  A computed SET input refers to a scalar tree just as a projection does.
  RETURNING borrows the projection's trees. The driver validates indexes
  against operand order before rendering.
- Correlated conditions own their subtrees. Set operations link complete
  statements. The builder already owns both branches. Dispatch borrows
  their views on the stack. CTE references use binding identities, so a
  recursive CTE definition does not need a cyclic object graph.
- Record operations use an implicit full-row projection or assignment.
  A bulk group stores its cardinality once. Explicit inserts and mutations
  can also reference a source SELECT, a conflict action and RETURNING
  expressions. CREATE VIEW borrows the defining statement. CREATE TABLE
  adds backend-specific types to the column and constraint symbols.
- Each expression tree occupies **one contiguous node range**. The full
  query can own multiple ranges. Keeping them separate lets a static
  projection coexist with a runtime filter and avoids copying a static
  tree to assemble a statement. Fixed expressions use
  `std::define_static_array`. Runtime scalar and window topology belongs
  to the query. ADL borrows fresh views for the duration of a call.
  Prepared handles keep their own compatibility checks and bind new values.

### Building runtime projections

A resolved field carries its column coordinates until projection. A
composed scalar can already own a linked range. The projection takes
that range when it owns the expression and the allocation resource
matches. Otherwise it emits into its own storage. For compound
expressions the builder adds up the sizes of the operands and operators
before emitting. A known seven-node expression therefore needs room for
seven nodes even in a monotonic arena.

The finished projection stores its tree alongside the values needed by
the typed binder. A CASE condition with both field and nested parameters
keeps the nested slot positions so the binder can interleave the two
sets of values. Window arguments bind before partition keys, ordering
expressions and frame offsets. No binder holds pointers into a tree.
Reusing an lvalue expression, copying a query and preparing a snapshot
all preserve independent ownership.

For incremental Boolean composition the final size is unknown. The
builder reserves space for the right subtree and its parent together,
growing geometrically within the node index limit. For two complete
predicates, the right subtree's width gives the distance between child
roots. The left root's parent is one node farther away. The builder
sets those links directly and copies the right subtree into the left
tree's resource. Neither subtree needs its internal links rebased.

The public Boolean operators still take ownership by value. Passing
an lvalue makes a reusable copy. The internal append operation consumes
the owned right operand by reference. Incomplete trees use the general
attachment path, and the same link validator checks every path before
rendering. See the [projection measurements](benchmarks/c21.md) and
[Boolean composition results](benchmarks/c21de.md).

### Reading a predicate from a C++20 backend

```cpp
#include <refql/sql/ast/statement.hpp>
namespace ast = refql::sql::ast;

bool is_conjunction(const ast::select_statement& query)
{
    auto tree = query.predicate;
    if (tree.empty() || !ast::valid_links(tree))
        return false;
    return tree.back().operation == ast::expression_op::logical_and
        && !ast::child(tree, 0).empty() && !ast::child(tree, 1).empty();
}
```

The root is last in postorder. Edges store 32-bit distances. The first
child lies before its parent. The next sibling and parent lie after the
child. Each node also stores the size of its subtree. Appending a parent
links only its direct children. Appending a complete tree preserves its
internal distances even if the buffer moves.

Validate links on the full tree before following them. `ast::child` returns
a borrowed subtree. `ast::traverse` calls the supplied functions on entry,
between siblings and on exit. It needs no scratch allocation or recursive
calls. Shape validation still checks field scope, domains, operand counts
and slot numbers separately. SQL drivers limit nested SELECT validation
and compound branch depth to 128 and compound operations to 65,535.
Flat Boolean and scalar depth uses the node range itself.

### Using an arena

```cpp
#include <refql/query.hpp>
#include <array>
#include <memory_resource>

struct sale { int units, price; };

auto totals(auto& db, int minimum)
{
    std::array<std::byte, 4096> buffer;
    std::pmr::monotonic_buffer_resource arena(buffer.data(), buffer.size());
    auto q = refql::dynamic_select<sale>(arena);
    auto units = refql::field<^^sale::units>;
    auto price = refql::field<^^sale::price>;
    q.where(units >= minimum);
    auto projected = q.project(refql::case_when(units > 0, units * price).otherwise(0));
    return refql::execute(db, projected);
}
```

`dynamic_select<T>(arena)` and `dynamic_select(source, arena)` borrow the
resource for the builder's joins, predicate nodes and runtime scalar
projection nodes. An independently constructed predicate can allocate its
own temporary storage before the builder takes it. Operand vectors,
nested conditions, SQL text, driver allocations and result containers
keep their existing policies. The [result PMR API](PMR.md) remains independent.

The resource must outlive all users of the buffers, including copies,
moved queries and queued jobs. Use a resource safe for the actual access
pattern. A monotonic resource works well for a batch of short-lived
queries on one thread. Destroy the queries before releasing it. Vector
growth leaves the previous allocation in the arena until release. A
long-lived mutable builder may benefit from a pool resource instead.
Omitting the resource keeps ordinary allocation and constant evaluation
available. No global memory resource is installed.
