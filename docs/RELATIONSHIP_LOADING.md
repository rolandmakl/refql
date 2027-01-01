# Loading related records

Use `#include <refql/relationships.hpp>` with the usual backend mapping
headers. A [join](JOINS.md) produces flat rows. Use `include` when you want
each root once with its own related records. Building the query performs
no I/O. There is no lazy database access when a member is read.

## Choosing a loading strategy

| What the application needs | Where to start |
|---|---|
| Several independent collections per parent | Use one `include` per collection. Choose `to_many` for a direct relationship and `through` for a junction. |
| A nested object graph | Nest includes along each required path. Use `to_one` for an optional record. |
| A page of parents with all their children | [Order and page the root](#filtering-paging-and-nesting) before adding includes. A limit on a flat join can cut a parent's collection short. |
| One related collection | Compare an include with a [join](JOINS.md) and C++ regrouping. Parent width, children per parent and round-trip cost can change which is faster. |
| Flat reports or totals | Project the required columns from a join. Use [grouping](GROUPING.md) and [aggregates](AGGREGATES.md) for summaries. |
| Parents that have matching children | Use [`where_has` or `where_missing`](RELATIONSHIP_PREDICATES.md) on the parent. Use [`where_exists`](RELATIONAL_QUERIES.md#cardinality-and-composition) for a manual correlation. A filter inside an include only restricts the children returned. |
| Specialized bulk processing | Consider separate queries when the same selection can be applied efficiently to parents and children. The application assembles the results by key. |

When several collections share the same root, each extra join can repeat
the rows from every other collection. For a book with three authors, five
categories and twenty reviews, a single flat join yields 300 combinations.
Two `through` paths and one `to_many` read 29 rows including the book.
Compare the [multiple-collection benchmark](BENCHMARKS.md#multiple-collections)
with the [single-collection control](BENCHMARKS.md#single-collection-control).

## Example

The examples use the entities below. `require` is the test helper that
unwraps a successful `refql::result`. Application code can check each
result and propagate its error instead.

```cpp
struct book { [[=refql::primary_key{}]] int id; std::string title; };
struct author { [[=refql::primary_key{}]] int id; std::string name; };
struct credit {
    [[=refql::foreign_key{^^book::id}]] int book_id;
    [[=refql::foreign_key{^^author::id}]] int author_id;
    int position;
};

constexpr auto by_book = refql::relationship_of<^^credit::book_id>;
constexpr auto by_author = refql::relationship_of<^^credit::author_id>;
constexpr auto authors = refql::through<^^credit::book_id, ^^credit::author_id>;
constexpr auto position = refql::field<^^credit::position>;
auto books = refql::select<book>().order_by(refql::field<^^book::id>.ascending());
auto query = books.include(authors.order_by(position.ascending()));
auto rows = require(refql::execute(db, query));
for (const auto& [work, writers] : rows) {
    // work is a book, writers is a std::vector<author>.
}
```

## Choosing a path

| Expression | Root | Included value |
| --- | --- | --- |
| `to_many(by_book)` | book | `std::vector<credit>` |
| `to_one(by_author)` | credit | `std::optional<author>` |
| `through<^^credit>` | book or author | Collection of the opposite endpoint |
| `through<^^credit::book_id, ^^credit::author_id>` | book | `std::vector<author>` |
| `through_keys(by_book, by_author)` | book | Same directed traversal, supports composite endpoints |

The first explicit endpoint points back to the root. Reverse the pair to
traverse in the opposite direction. Inference requires exactly two links
and exactly one targeting the root. Use explicit endpoints for a
self-referencing junction, for a table with extra relationships, or to
configure the child query before attaching it. A composite endpoint is
one ordered `relationship_of<^^placement::tenant, ^^placement::number>`.
Scalar paths also accept a reflected foreign key field. Both enforced
and logical references are supported.

A missing, filtered or NULL target yields an empty optional or collection.
More than one match for a single relationship fails the read. Junction
duplicates are retained. Results own their data, including repeated
occurrences of the same target.

## Filtering, paging and nesting

Complete root filters, ordering and paging before the first include.
Each edge has independent predicates and ordering. Use
`edge.resolve_as<int>(name)` to check a runtime field before calculating
a child filter, order or projected result. The child query owns its
operands. See the [computed child example](../tests/query/expression_writes.cpp).

The following loads up to ten books. Each has up to two author names
and a separate list of credits paired with their optional authors.

```cpp
auto credits = refql::select<credit>().order_by(position.ascending())
    .include(refql::to_one(by_author));
auto first_two = authors.where(position > 0).order_by(position.ascending())
    .limit(2).project(refql::field<^^author::name>);
auto report = books.limit(10)
    .include(first_two)
    .include(refql::to_many(by_book, credits));
```

A collection's offset and limit apply separately to each parent. Supply a
unique order for repeatable pages. Paging a `to_one` would mask duplicate
matches and is rejected. Nesting is explicit and finite. For instance,
`authors.include(refql::to_many(by_author))` loads each author's credits.
Sibling collections are queried independently, avoiding a Cartesian product.

## Choosing the result

Project the root before attaching edges to fetch selected columns.
For example, `books.project(refql::field<^^book::title>).include(authors)`
yields a title and an author vector. Association keys needed by the loader
are selected privately. Project an edge to include junction data.

```cpp
struct contribution { int rank; std::string who; };
auto contributions = authors.project<contribution>(
    refql::into<^^contribution::rank>(position),
    refql::into<^^contribution::who>(refql::field<^^author::name>));
auto by_title = books.project(refql::field<^^book::title>).include(contributions);
```

The default tuple contains the root followed by each inclusion in order.
Finish with an aggregate projection to give the components names.
Positional mapping requires matching types in declaration order. Explicit
mapping can reorder components, keep the whole root with `refql::root`,
or take individual root fields. Each inclusion must be consumed exactly
once. `included<0>` is the first inclusion.

```cpp
struct details { book info; std::vector<author> authors; };
auto named = query.project<details>();

struct summary_row { std::string title; std::vector<author> authors; };
auto summary = query.project<summary_row>(
    refql::into<^^summary_row::authors>(refql::included<0>),
    refql::into<^^summary_row::title>(refql::field<^^book::title>));
```

Final mapping moves values out of the materialized components. To reduce
the number of columns read from the database, project the root or edge
before assembly.

## Runtime selection

A dynamic builder accepts the same typed descriptors and projections.
A runtime path selects an existing relationship by its persisted local
column names in declaration order. The endpoint types and cardinality
remain part of the C++ result type. A partial composite, wrong target or
unknown field returns an error. For a direct path, pass the checked link
to `to_one` or `to_many`.

```cpp
auto incoming = require(refql::resolve_relationship<credit, book>("book_id"));
auto outgoing = require(refql::resolve_relationship<credit, author>("author_id"));
auto path = require(refql::through_keys(incoming, outgoing));
auto rank = require(path.resolve(refql::source<credit>, "position"));
auto name = require(path.resolve(refql::source<author>, "name"));
auto edge = require(path.where(require(rank.greater(0)))
    .order_by(rank.ascending()).limit(1).project(name));
auto dynamic = books.dynamic().include(edge);
auto result = require(refql::execute(db, dynamic));
```

Keep the descriptors returned by modifiers. Runtime projections yield
dynamic rows with the same checked accessors as ordinary queries.
Use `authors.dynamic()` to retain static endpoints and choose fields at runtime.

## Execution and lifetime

```cpp
auto plan = require(refql::prepare_select(db, summary));
std::pmr::monotonic_buffer_resource arena;
refql::pmr::memory_resource memory{arena, 1000};
auto values = require(plan.execute(summary, memory));
auto cursor = require(plan.stream(summary, memory, refql::relationship_page{32}));
while (auto row = require(cursor.next())) {
    // Each row owns its data and may be moved out.
}
```

Include the [backend PMR codec header](PMR.md) when using a resource.
`refql::pmr::result_t<decltype(summary)>` names the allocator-aware row.
Result vectors, nested collections, generated records and supported
payloads use the caller's resource. Scratch buffers, plans and driver
allocations use ordinary storage. The resource must outlive the stream,
all returned objects and any pending jobs. A monotonic arena retains
released pages until reset. Use a reusable pool for long-running streams.

A prepared plan stays on its connection. Reuse it with new bound values
of the same query type and shape. A different runtime projection, path,
ordering or predicate structure requires another plan. Use one connection
serially. With [async mapping](ASYNC.md), `async::execute(workers, query)`
runs a whole graph on one worker. `async::prepare_select` retains that
affinity. `async::stream(plan, query, {.capacity = 8}, memory,
refql::relationship_page{32})` separates delivery capacity from root page
size. Use a thread-safe resource for concurrent access. Eager jobs check
cancellation between batches. Streaming checks delivery cancellation
between reads. An active native statement can finish first.

Each read uses a root SELECT and one additional SELECT per batch of up to
128 parents per edge, subject to the backend parameter limit. The database
matches keys, including composite keys, and returns a parent position with
each child. An empty parent set requires no child execution. Ordinary
queries do not run additional statements.

Streams finish each root page before loading its children. The default is
128 roots per page. Streaming requires a root primary key, appends missing
primary key terms to the order and advances by offset. Child fan-out and
the bytes held by a single page remain data-dependent. Use child limits
where needed. Eager execution also works with keyless roots.

Use a single root source and row-preserving queries. Aggregation, DISTINCT,
windows and keyset boundaries on child reads are outside this interface.
No transaction is opened automatically. Concurrent changes can affect
later child reads or shift offset pages. If the graph must reflect a single
snapshot, choose the transaction and isolation level explicitly.

See the [shared integration tests](../tests/query/relationships.cpp) and
[benchmark comparison](BENCHMARKS.md#m23-relationship-loading).
