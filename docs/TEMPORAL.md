# Dates, times and durations

Use `<refql/query.hpp>` with the mapping header for your backend. Portable
timestamps describe UTC instants. A date is a civil day, and a duration
measures elapsed time. All three are represented with `std::chrono`.

## Expiration and elapsed time

```cpp
using namespace std::chrono;

struct event {
    [[=refql::primary_key{}]] int id;
    sys_seconds started;
    std::optional<sys_seconds> finished;
    seconds timeout;
};

inline constexpr auto started = refql::field<^^event::started>;
inline constexpr auto finished = refql::field<^^event::finished>;
inline constexpr auto timeout = refql::field<^^event::timeout>;

auto overdue = refql::select<event>()
    .where(started + timeout < refql::now())
    .where(finished.is_null());

auto elapsed = finished - started;
auto durations = refql::select<event>().project(
    refql::date_of(started), elapsed,
    refql::duration_count<minutes>(elapsed));

auto extend = refql::update<event>()
    .set(timeout, timeout + 30s)
    .where(finished.is_null())
    .returning(started + timeout);
```

`refql::now()` returns a whole-second UTC database statement clock. A
prepared query reads it again when executed. SQLite uses `unixepoch()`.
PostgreSQL uses `statement_timestamp()` truncated in UTC. The existing
[clock default](DEFAULTS.md#literal-and-clock-defaults) on PostgreSQL
uses transaction time. To share an exact cutoff across multiple statements,
capture `std::chrono::floor<seconds>(system_clock::now())` once and pass
the resulting `sys_seconds` as a bound operand.

Each row of `durations` has a `sys_days`, an `optional<seconds>` and an
`optional<int64_t>`. The last two are empty for an unfinished event.
A SQL filter on `finished` does not change the compile-time result type.

## Runtime fields

```cpp
auto expiry_query(std::string_view column, std::chrono::sys_seconds cutoff)
{
    auto q = refql::dynamic_select<event>();
    auto start = require(q.resolve_as<std::chrono::sys_seconds>(column));
    auto span = require(q.resolve_as<std::chrono::seconds>("timeout"));
    q.where(start + span < cutoff);
    return q.project(refql::year(start), start + span);
}
```

Here `require` unwraps a successful result as in the
[tests](../tests/query/temporal.cpp). Resolve an optional field with
its complete type, for example `resolve_as<std::optional<sys_seconds>>`.
The same typed operations work with the resulting runtime field.
For two initially unknown types, check the operation and its result.

```cpp
auto q = refql::dynamic_select<event>();
auto begin = require(q.resolve("started"));
auto span = require(q.resolve("timeout"));
auto deadline = require(begin.add(span));
auto expiry = require(deadline.as<std::chrono::sys_seconds>());
auto query = q.project(expiry);
```

An invalid field, unit or nullability produces an error. `as<T>()` checks
the existing type. Use an explicit cast to change precision. A prepared
plan may rebind amounts of the same type. A change to the operation, field
or unit changes the plan's shape.

## Storage

| C++ type | SQLite INTEGER | PostgreSQL |
|---|---|---|
| `sys_days` | Days since 1970-01-01 | `date` |
| `sys_seconds` | Unix seconds | `timestamptz`, whole seconds |
| `sys_time<milliseconds>` | Unix milliseconds | `timestamptz`, whole milliseconds |
| `sys_time<microseconds>` | Unix microseconds | `timestamptz` |
| `refql::time_of_day` | Microseconds since midnight | `time` |
| `days`, `hours`, `minutes`, `seconds`, `milliseconds`, `microseconds` | Signed ticks in the declared unit | `bigint` ticks in the declared unit |

`refql::time_of_day{12h + 30min}` has a `since_midnight` member. Both
codecs accept the SQL endpoint `24:00:00` and reject negative or later
times. `refql::postgres::time_of_day` names the same type. The existing
PostgreSQL `date` and `timestamptz` aliases continue to denote `sys_days`
and `sys_time<microseconds>`. PostgreSQL's local timestamp and mixed
month/day/time interval remain [native types](POSTGRES_NATIVE.md).

The reflected C++ type supplies the unit. SQL column types alone cannot
distinguish seconds from milliseconds in integer storage. Changing a
unit in a mapped record may therefore require a data migration even if
schema validation passes. Decoding a timestamp with excess fractional
precision is an error. Duration counts use signed integer storage.
Floating-point durations, nanosecond persistence, local civil timestamp
conversion and named time zones are outside the portable API.

## Arithmetic and extraction

| Expression | Result |
|---|---|
| `instant + duration`, `duration + instant`, `instant - duration` | UTC timestamp, promoted to the finer precision if needed |
| `end - begin` | Elapsed duration at the finer timestamp precision |
| `duration + duration`, `duration - duration` | Duration in the finer unit |
| `date + days`, `days + date`, `date - days` | `sys_days` |
| `date - date` | `days` |
| `refql::abs(duration)` | Same duration type |
| `refql::duration_cast<Unit>(duration)` | Duration in `Unit`, truncating toward zero |
| `refql::duration_count<Unit>(duration)` | Signed 64-bit count after conversion to `Unit` |
| `refql::time_point_cast<Unit>(instant)` | Timestamp in seconds, milliseconds or microseconds, truncating toward the Unix epoch |
| `refql::floor<Unit>(instant)` | Start of the UTC unit, rounding down. Days return `sys_days`, hours and minutes return `sys_seconds` |
| `refql::date_of(instant)`, `refql::time_of(instant)` | `sys_days`, `refql::time_of_day` |
| `refql::year`, `month`, `day`, `weekday`, `day_of_year` | Integer calendar parts of a date or instant. ISO Monday = 1, Sunday = 7. January 1 = day 1 |
| `refql::hour`, `minute`, `second`, `microsecond` | Integer clock parts of an instant or time of day. Microsecond is the fractional part in 0–999999 |
| `refql::start_of_week`, `start_of_month`, `start_of_quarter`, `start_of_year` | First civil date of that period, with Monday starting a week |
| `refql::add_days`, `add_months`, `add_years` | Same date or instant type. The second operand is an `int` or integer expression of that type |

For one microsecond before the epoch, `floor<seconds>` yields -1 second
and `time_point_cast<seconds>` yields zero. A date plus one day advances
one civil day. `started + 24h` advances exactly 86,400 seconds. Calendar
arithmetic uses UTC and clamps to the destination month's last day.
January 31, 2024 plus one month becomes February 29. Adding a year to
that result gives February 28, 2025. Specify calendar months and years
with `add_months` and `add_years`. Their lengths depend on the date.

Match comparison and assignment types exactly. For example, compare
`timeout` with `seconds{120}` or compare `duration_count<minutes>(timeout)`
with `2`. Convert a promoted subsecond instant before assigning it to
a whole-second field. Checked operations report out-of-range values
through the executing operation. Use years 1 through 9999 for portable
calendar calculations. Backend storage limits outside that range differ.
SQLite computes calendar parts in C++20 with signed integer ticks.
PostgreSQL uses UTC conversions and native calendar operations, independent
of the session's time zone.

## Reporting and indexes

```cpp
auto month_key = refql::start_of_month(started);
auto report = refql::select<event>()
    .group_by(month_key)
    .order_by(month_key.ascending())
    .project(month_key, refql::count(), refql::sum(timeout),
             refql::avg(timeout));
```

`min` and `max` retain the input type. `sum` preserves duration units.
Like other integer averages, `avg` returns an optional `double` in the
input's tick unit, so a fractional tick survives. For a different unit
choose the conversion deliberately. Casting each row to minutes before
averaging discards the seconds of each observation.

The same expressions work in windows, updates, RETURNING, relationship
filters, prepared statements, streaming and PMR results. See the
[async and relationship tests](../tests/query/temporal_modes.cpp).

The persistent schema subset covers comparisons between matching
columns and `date_of`, `start_of_month` and `start_of_year` applied
directly to a `sys_seconds` column. Reuse an indexed expression through
a named [schema token](CONSTRAINTS.md).

```cpp
inline constexpr auto bucket = refql::schema_expr<[] {
    return refql::start_of_month(started);
}>;

consteval auto schema_of(std::type_identity<event>)
{
    return refql::schema{
        refql::check{"valid_period", finished >= started},
        refql::index{"events_by_month", bucket}
    };
}
```

Define `schema_of` before the first schema use. A generated date can also
be declared directly inside the entity.

```cpp
struct archive {
    std::chrono::sys_seconds created;
    [[=refql::generated_column{refql::date_of(refql::field<^^archive::created>)}]]
    std::chrono::sys_days created_on;
};
```

These definitions use native deterministic SQL and require no installed
SQLite callback when another application writes the table. Use values in
the shared calendar range. SQLite's native date functions may return NULL
outside their supported range. `now()` is excluded from stored expressions.
A raw timestamp range with bound endpoints is often the simplest way to
use an ordinary timestamp index.

[Comparison with equivalent SQL](benchmarks/m31.md)
