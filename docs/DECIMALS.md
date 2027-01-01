# Exact decimals and monetary values

Use `<refql/decimal.hpp>` in C++20 code. Include `<refql/query.hpp>` and the
corresponding database header to use reflected expressions. Each value has
one signed 64-bit coefficient. The scale counts digits after the decimal
point and ranges from 0 to 18. A currency tag identifies a unit at compile
time. Both types occupy eight bytes and hold no pointers.

```cpp
struct EUR {};
using euro = refql::money<EUR, 2>;
using rate = refql::decimal<4>;

constexpr auto price = euro::from_minor(1999);
constexpr auto tax_rate = rate::from_raw(2700);

auto tax = refql::multiply<2>(price, tax_rate, refql::rounding::half_even);
auto amount = euro::parse("19.99");
```

`price` represents €19.99. The rate is 0.2700. The calculation produces
`result<euro>` containing €5.40. The factories take signed integer
coefficients. `minor()` returns 1999 and `raw()` works for both types.
`to_string()` writes a locale-independent fixed number of fractional
digits. `parse()` accepts an optional sign and digits, optionally followed
by a decimal point and more digits. Extra trailing zeroes are harmless.
Exponents, spaces, currency symbols, nonzero excess precision and overflow
return errors. No conversion passes through a floating-point value.

The scale also determines the range. `decimal<2>` reaches
92,233,720,368,547,758.07, while `decimal<18>` reaches
9.223372036854775807. Choose enough integer digits for intermediate
values, totals and credits. The library treats currency tags as distinct
C++ types. Applications define those tags and any exchange-rate policy.

## Querying invoices

```cpp
struct invoice
{
    [[=refql::primary_key{}]] int id;
    euro net;
    rate tax;
    std::optional<euro> discount;
};

constexpr auto net = refql::field<^^invoice::net>;
constexpr auto tax_field = refql::field<^^invoice::tax>;
constexpr auto discount = refql::field<^^invoice::discount>;
constexpr auto rounding_rule = refql::rounding::half_even;

auto lines = refql::select<invoice>()
    .where(net >= euro::from_minor(1000))
    .project(net, refql::multiply<2>(net, tax_field, rounding_rule),
             net - refql::coalesce(discount, euro{}));

auto totals = refql::select<invoice>()
    .project(refql::sum(net), refql::avg<2>(net, rounding_rule));
```

A filter on a field and a matching amount compares coefficients directly
and can use an ordinary index. Comparisons and assignments require the
same currency and scale. Convert explicitly if the scales differ.
Addition and subtraction align compatible amounts at the finer scale.
Multiplication by a signed integer preserves scale. Multiplying an amount
by a decimal rate adds their scales, so `net * tax_field` has type
`money<EUR, 6>` as its result domain. Two monetary amounts cannot multiply.
Dividing two amounts of the same currency gives a dimensionless decimal.

A normal product must fit its own result type before any further operation.
Use `multiply<S>` to retain a wide intermediate and round once at scale
`S`. Use `divide<S>` for division and `rescale<S>` to change scale. These
operations default to `rounding::exact`. Division by zero and a final
coefficient outside the signed range fail. A NULL arithmetic operand
propagates SQL NULL. Use `coalesce` to select a replacement explicitly.

The same named operations on C++ values return checked `result<T>`
objects. Use `refql::add` and `refql::subtract` for checked host sums and
differences. Operators on fields construct a query and perform no I/O.

## Rounding

| `refql::rounding` | 1.225 to scale 2 | −1.225 to scale 2 | Rule |
|---|---:|---:|---|
| `exact` | Error | Error | Reject a nonzero remainder |
| `toward_zero` | 1.22 | −1.22 | Discard the remainder |
| `floor` | 1.22 | −1.23 | Round toward negative infinity |
| `ceil` | 1.23 | −1.22 | Round toward positive infinity |
| `half_away_from_zero` | 1.23 | −1.23 | Nearest, with ties away from zero |
| `half_even` | 1.22 | −1.22 | Nearest, with ties to an even coefficient |

Rounding individual lines before summing can change an invoice total.
Specify where rounding happens according to the application's rules.

`min`, `max` and `sum` keep the input unit and scale. `avg<S>` uses the
exact sum and non-NULL count, then rounds once. The result is optional,
including for an empty group or window. A sum may exceed 64 bits during
accumulation if its final coefficient fits. An average can succeed even
when the corresponding sum would overflow. Each window result must fit.

## Runtime fields and prepared queries

The following example uses `require` as the result-unwrapping helper from
the [integration tests](../tests/query/decimal.cpp).

```cpp
auto q = refql::dynamic_select<invoice>();
auto price_field = require(q.resolve_as<euro>("net"));
auto rate_field = require(q.resolve_as<rate>("tax"));
auto calculated = refql::multiply<2>(price_field, rate_field, rounding_rule);

auto left = require(q.resolve("net"));
auto right = require(q.resolve("tax"));
auto product = require(left.multiply(right, 2, rounding_rule));
auto checked = require(product.as<euro>());
auto projection = q.project(calculated, checked);
```

`resolve_as<T>` checks the complete mapped type, including optionality.
For names and scales supplied at runtime use `add`, `subtract`, `multiply`,
`divide`, `negate` and `rescale` on resolved fields or intermediate
numbers. `as<T>()` checks the result, including currency and nullability.
A user-selected field with an incompatible unit fails before SQL execution.
Resolve the type before passing the expression to an aggregate or window.

Scale and rounding are part of the prepared shape. Amounts are owned
binding values and can change on each execution. The ordinary materializer,
PMR result containers, borrowed views, asynchronous jobs and relationship
predicates all use the same coefficient representation.

## Storage and schema

| Backend | Representation | Arithmetic |
|---|---|---|
| SQLite | `INTEGER` | Checked C++20 scalar and window callbacks on the connection |
| PostgreSQL | `BIGINT` | Native integer operations, exact `NUMERIC` intermediates, checked casts back to `BIGINT` |

Raw SQL clients see 1999 for €19.99. A physical column alone cannot
identify a currency or scale. Schema validation checks the physical type
and declared schema expressions. Changing the currency or scale requires
an application migration even when that validation passes. PostgreSQL's
existing `refql::postgres::numeric` remains available for native arbitrary
precision. It has a separate codec and range.

Use `default_value{euro::from_minor(50)}` for a constant default. A
`schema_expr` lambda can express direct same-scale sums and differences
or a natural-scale product of fields and literals. SQLite guards these
operations against integer overflow with deterministic native SQL. A
generated column or expression index needs no connection-local function.
Rounded operations, division and nested decimal arithmetic belong in
runtime queries. The [schema test](../tests/query/decimal.cpp) exercises
a generated total, a CHECK, an expression index and validation.

See the [benchmark](benchmarks/m32.md), the [C++20 arithmetic tests](../tests/cpp/decimal.cpp)
and the [exact rational reference](../tests/cpp/decimal_reference.py).
