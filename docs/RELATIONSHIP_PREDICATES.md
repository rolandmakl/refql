# Filtering and counting related records

Use `#include <refql/relationships.hpp>` with your backend mapping headers.
The examples use the [book, credit and author declarations](RELATIONSHIP_LOADING.md#example)
and the same `require` helper to unwrap successful results.

## Which books have a matching author?

```cpp
constexpr auto name = refql::field<^^author::name>;
constexpr auto id = refql::field<^^book::id>;
constexpr auto title = refql::field<^^book::title>;
constexpr auto credits = refql::to_many(by_book);
auto match = authors.where(name == "A").where(position == 1);

auto first = books.where_has(match);
auto others = books.where_missing(match);
auto either = books.where(refql::has(match) || refql::missing(credits));
auto rows = require(refql::execute(db, first.include(authors)));
```

A book qualifies for `first` if **the same credit** links it to author A
in position 1. Two separate calls to `where_has` allow different credits
to satisfy the two conditions. Use `has` and `missing` with `&&`, `||`
and `!` to combine tests with ordinary predicates.

The database evaluates a correlated `EXISTS` or `NOT EXISTS` in the
parent statement. Each input row can pass once, regardless of how many
children match. The last line adds an independent [include](RELATIONSHIP_LOADING.md)
that loads **all** authors of qualifying books. Use `first.include(match)`
to return only matching authors. Omit the include to avoid loading children.

## Paths and missing rows

* A direct `to_one(by_author)` starts at a credit and tests its author.
  A `to_many(by_book)` starts at a book and tests its credits.
* Use `books.where_has(refql::through<^^credit>)` when the parent determines
  a unique direction. Use a directed path such as `authors` with the free
  functions or a self-referencing junction. [Composite endpoints](RELATIONSHIP_LOADING.md#choosing-a-path)
  use `through_keys`. All parts must compare equal.
* Nest tests with `books.where_has(credits.where_has(refql::to_one(by_author).where(name == "A")))`.
  Each level has its own source scope. A junction filter can reference
  both the target and the linking record.
* Ordinary SQL equality applies. A NULL reference, missing target or
  filtered-out target supplies no match. A dangling junction row does
  not count as a target. To detect the junction row itself, test `credits`.
* Even for a logical `to_one`, existence tests only ask whether any row
  matches. They do not perform the single-target cardinality check of
  an include.

Only filters belong inside these tests. Put projections, includes, sorting
and paging on the parent or a separate include. For a correlation outside
declared paths use [explicit subqueries](RELATIONAL_QUERIES.md#cardinality-and-composition).

## Counting, projecting and ordering

```cpp
auto n = refql::related_count(authors);
auto ranked = refql::select<book>().where(n >= 2)
    .order_by(n.descending(), id.ascending()).limit(25);
auto pairs = ranked.project(title, n);
struct summary { std::string title; std::int64_t n; };
auto named = ranked.project<summary>(
    refql::into<^^summary::title>(title), refql::into<^^summary::n>(n));
auto just_counts = books.project(refql::related_count(authors.where(name == "A")));
```

A correlated `COUNT(*)` returns a non-null `std::int64_t` per parent,
including zero for an empty path. Duplicate matching credits each count
once, even if they point to the same author. All six integer comparisons
are available. Thresholds must fit a signed 64-bit integer.

A count can also participate in a calculation. For example,
`books.where((n + 1) > 3).project(title, n + 1)` includes one additional
contributor in each total. To store a total in a mapped `std::int64_t`
column, pass the count to [SET](RELATIONAL_QUERIES.md#computed-writes).
The database evaluates the count for the current parent. RETURNING can
read the stored column. It cannot run the correlated count itself.

Counts preserve input rows. Keep them out of grouped projections and
ungrouped aggregate lists. Count ordering supports limit and offset.
Use an ordinary field order for keyset paging or `DISTINCT`. Add a unique
tie breaker for reproducible pages. Reusing the same count in multiple
clauses emits a subquery at each use.

## Runtime selection

```cpp
auto incoming = require(refql::resolve_relationship<credit, book>("book_id"));
auto outgoing = require(refql::resolve_relationship<credit, author>("author_id"));
auto path = require(refql::through_keys(incoming, outgoing));
auto field = require(path.resolve(refql::source<author>, "name"));
auto filtered = path.where(require(field.equal(std::string("A"))));

auto q = refql::dynamic_select<book>();
q.where_has(filtered);
q.order_by(id.ascending());
auto selected = require(q.resolve("title"));
auto query = require(q.project(std::array{selected}, refql::related_count(filtered)));
```

Resolution checks persisted names, endpoints and operand types. The
variable-width prefix produces a dynamic row, followed by a typed count
in the result tuple. A typed select checks the path and fields before
switching to dynamic clause storage for a relationship filter or count
order. Keep the returned builder. Subsequent calls on a named dynamic
builder modify it in place. Projected types remain checked at compile time.

## Custom domain operands

Suppose a publisher wants books with at least one contract paying a
royalty of 12.50% or more. A rate is a domain type in C++ and an integer
number of basis points in the database. The threshold must bind as
`1250`. Binding a percentage as `12.5` would change which books qualify.

### Why the extra overload?

An ordinary `select<contract>().where(rate >= minimum)` retains the C++
type of `minimum` until execution. The driver can call its
`codec<royalty_rate>` directly. A relationship test on `select<book>()`
must also accommodate filters on contracts, authors and other paths
chosen at runtime. The parent builder stores their operands together in
a [fixed variant of owning scalars](../include/refql/query/relationship_operand.hpp).
It does this for both typed and dynamic relationship tests.

When the [path is captured](../include/refql/query/relationship_predicate.hpp),
the child type is still known, but there is no connection or statement.
At execution the backend is known, but the variant holds only the scalar.
`relationship_operand` bridges those two steps. Argument-dependent lookup
(ADL) finds the overload in the domain type's namespace. It returns the
logical database value. The driver handles the wire format.

### One conversion shared by both drivers

Define the rate and overload before building any queries. The factory
checks the range once so every rate, including a query threshold, is valid.

```cpp
namespace publishing {
class royalty_rate {
    int points_ = 0;
    explicit constexpr royalty_rate(int points) : points_(points) {}

public:
    constexpr royalty_rate() = default;
    static constexpr std::optional<royalty_rate> from_basis_points(int points)
    {
        if (points < 0 || points > 10'000)
            return std::nullopt;
        return royalty_rate{points};
    }
    constexpr int basis_points() const { return points_; }
};

constexpr int relationship_operand(royalty_rate rate)
{
    return rate.basis_points();
}
} // namespace publishing

using publishing::royalty_rate;
struct contract {
    [[=refql::primary_key{}]] int id;
    [[=refql::foreign_key{^^book::id}]] int book_id;
    royalty_rate rate;
};
```

For ordinary writes and reads, use the specialization for your backend.
Both reuse the same conversion for writes and validate stored values on
read. The SQLite codec delegates integer binding to the statement.

```cpp
template<>
struct refql::sqlite::codec<royalty_rate> {
    static constexpr auto storage = storage_class::integer;
    static result<void> bind(statement& stmt, int slot, royalty_rate rate)
    {
        return bind_value(stmt, slot, relationship_operand(rate));
    }
    static result<royalty_rate> read(const row_view& row, int column)
    {
        return read_value<int>(row, column).and_then([](int points) -> result<royalty_rate> {
            auto rate = royalty_rate::from_basis_points(points);
            if (!rate) return codec_error("invalid royalty rate");
            return *rate;
        });
    }
};
```

The PostgreSQL codec delegates binary encoding and decoding to `codec<int>`.

```cpp
template<>
struct refql::postgres::codec<royalty_rate> {
    static constexpr auto type = data_type::integer;
    static result<std::string> encode(royalty_rate rate)
    {
        return codec<int>::encode(relationship_operand(rate));
    }
    static result<royalty_rate> decode(std::string_view bytes)
    {
        return codec<int>::decode(bytes).and_then([](int points) -> result<royalty_rate> {
            auto rate = royalty_rate::from_basis_points(points);
            if (!rate) return codec_error("invalid royalty rate");
            return *rate;
        });
    }
};
```

### Compare a direct filter with a relationship filter

Assume book 1 has contracts at 8% and 15%, book 2 has one at 12.50%,
and book 3 has none. The same typed comparison works in both queries.

```cpp
constexpr auto rate = refql::field<^^contract::rate>;
constexpr auto contracts = refql::to_many(refql::relationship_of<^^contract::book_id>);
constexpr auto minimum = royalty_rate::from_basis_points(1250).value();
auto eligible = rate >= minimum;

auto direct = refql::select<contract>().where(eligible);
auto matches = contracts.where(eligible);
auto qualifying_books = refql::select<book>().where_has(matches)
    .order_by(refql::field<^^book::id>.ascending())
    .project(refql::field<^^book::id>, refql::related_count(matches));

auto contracts_found = require(refql::execute(db, direct));
auto books_found = require(refql::execute(db, qualifying_books));
```

The direct query returns the 15% and 12.50% contracts. The second query
returns `(1, 1)` and `(2, 1)`. The first number is the book ID and the
second is its qualifying contract count. Both the existence test and the
count bind `1250`. The comparison still requires a `royalty_rate` in C++.

**Validation matters.** Relationship binding calls the scalar codec, so a
check implemented only inside the custom codec's `bind` or `encode` would
be skipped. Validate fallible input before constructing the predicate.
The overload must return an owning supported scalar directly. A `result`
or a borrowed text view is unsupported. Returning a byte vector would
bind a blob, even if those bytes encode an integer.

If the overload is absent and the type is unsupported, preparing
or executing the relationship query reports an unsupported operand.
An implicit conversion to `int` alone does not opt in.

## Execution and ownership

Queries own filter values. The shared parameter storage preserves the
exact types of supported integer, Boolean, float, double, text
(`std::string`), blob (`std::vector<std::byte>`) and
`std::chrono::sys_seconds` values. See [custom domain operands](#custom-domain-operands)
for user-defined types.

Prepared queries can rebind values and thresholds. Changing the
path, nested comparison, list width or order changes the prepared shape.

The same filters work on updates and erases, including prepared writes
and ordinary `returning` projections.

```cpp
auto rename = refql::update<book>().set(title, "new").where_has(match);
auto remove = refql::dynamic_erase<book>();
remove.where_missing(credits);
auto deleted_ids = remove.returning(id);
```

The usual transaction and error contracts apply. SELECTs support
prepared execution, streams, borrowed callbacks and async submission.
[Caller-owned PMR resources](PMR.md) govern owning results, including
nested includes. Keep the resource alive through async completion and
until all allocated results are destroyed. Query descriptions and filter
storage use ordinary allocations.

## Choosing a plan

Use existence for a yes/no question. Index the child columns that link
back to the parent and consider filter columns in the same index.
When few children qualify, a join starting from a selective child index
can be competitive. For totals over most parents, compare grouped joins
and pre-aggregation. Preserve parents with zero matches using a left join
and count a non-null child key. See the [measurements on both backends](BENCHMARKS.md#m24-relationship-predicates).
