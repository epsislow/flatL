# Native module `date`

**Calendar, clock, and formatting** aligned with sside **`fdate`** / **`parseRelativeDate`**. **Core** — always linked into `flvm` / `flatl`; call `date.*` directly. Optional alias:

```text
use native date with D
```

Human-facing **string profiles** (`DD.MM.YYYY`, …) live on **`str.to_date`** / **`str.to_time`** / **`str.to_datetime`** — see [str.md](./str.md). **`json.*`** does **not** parse datetimes; JSON fields stay **STRING** until you call **`date.*`** or **`str.to_*`**.

## Representations

| Concept | VM type | Example |
|---------|---------|---------|
| Calendar day (naive) | STRING | `"2026-09-30"` |
| Time of day (naive) | STRING | `"15:30:00"` |
| Datetime (naive or with offset in text) | STRING | `"2026-09-30T15:30"`, `"2026-09-30T12:00:00+03:00"` |
| Absolute instant | NUMBER | Unix **seconds UTC** (e.g. `1790769600`) |
| User display | STRING | Output of **`date.format`** |

There is **no** `VAL_DATE` tag. Use **NUMBER** seconds for compare, add, and epoch math.

For measuring short elapsed durations or profiling code, use the separate monotonic [`clock` module](./clock.md). `date.now()` has second-level granularity and is not a performance timer.

## Line modifiers and errors

See [SPECIFICATION.md](../SPECIFICATION.md) §1.2.2. On recoverable failure (invalid parse, bad offset, bad format input, …):

| Modifier | Effect |
|----------|--------|
| *(none)* | **PANIC** — reason **`date.<fn>`** or **`date.<fn>.…`** (`.args` / `.type` / `.src` / `.fmt` / `.range` / …) |
| **`?`** | No bind; next line runs |
| **`~`** | No bind; **`#or.*`** for that line |

## Run offset (`±HH:MM`)

| Mechanism | Role |
|-----------|------|
| **`date.run_offset('+03:00')`** | Sets **local wall** offset for **`date.format`** tokens without **`U`**, and for **`date.today()`** |
| **`date.run_offset('Z')`** / **`'+00:00'`** / **`''`** | Reset to UTC wall (no run offset) |
| **`FLAT_DATE_RUN_OFFSET=+03:00`** | Same as run offset at VM start (before first **`date.run_offset`**) |
| **`FLAT_DATE_NOW_SEC=<n>`** | Fixed **now** for tests (`date.now()`, **`parse_auto('now')`**, **`+Nd`** anchors) |

**No IANA** time zones (`Europe/…`) — only fixed offsets in strings or run offset.

Token **`Z`** in a format string returns **UTC − local** offset in minutes (same convention as sside **`getTimezoneOffset`**), using the active run offset as “local”.

## Function reference

### Format (`date.format`)

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `format(src)` | STRING or NUMBER (sec/ms) | STRING | **`date.format.args`** / **`.src`** |
| `format(src, fmt)` | + format pattern | STRING | **`date.format.args`** / **`.src`** / **`.fmt`** |

Default format when the second argument is omitted: **`YYYY-MM-DD`**. Formatting fails with **`date.format.fmt`** if the expanded result does not fit the output buffer.

Format tokens (longest match; **`U`** = UTC component):

| Token | Meaning |
|-------|---------|
| `ISO` | `YYYY-MM-DDTHH:mm:ss.sssZ` (UTC) |
| `YYYY`, `MM`, `DD`, `HH`, `hh`, `mm`, `ss`, `A` | Local wall (run offset or UTC if unset) |
| `YYYYU`, `MMU`, `DDU`, `HHU`, `hhU`, `mmU`, `ssU`, `AU` | UTC components |
| `Z` | Offset minutes (see above) |

```text
#main
  date.format(1790769600000, 'DD.MM.YYYY') -> label
  io.outln(label)
  OK
```

### Parse

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `parse_auto(s)` | STRING or NUMBER | NUMBER (sec UTC) | **`date.parse_auto.args`** / **`.type`** / **`date.parse_auto`** |
| `parse(s, fmt)` | STRING + strict pattern | NUMBER (sec UTC) | **`date.parse.args`** / **`.fmt`** / **`.empty`** / **`date.parse`** |

**`parse_auto`** accepts **`now`**, **`+2d`**, **`+2d+3h`**, ISO day/datetime, **`Z` / `±HH:MM`**, and numeric **sec** or **ms** (large magnitudes treated as ms). Anchored day + suffix: **`2026-09-30-20s`**.

**`parse`** matches **`fmt`** literally (tokens **`YYYY`**, **`MM`**, **`DD`**, **`HH`**, **`mm`**, **`ss`**, fixed punctuation).

### Clock

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `now()` | — | NUMBER (sec UTC) | — |
| `today()` | — | STRING `YYYY-MM-DD` | — |

### Arithmetic and compare

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `add(base, mod)` | STRING or NUMBER, modifier (`+2d`, …) | Same kind as `base` | **`date.add.args`** / **`.base`** / **`.mod`** |
| `cmp(a, b)` | STRING or NUMBER | **−1**, **0**, **1** | **`date.cmp.args`** / **`.src`** |

### Seconds and time-of-day

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `to_seconds(x)` | STRING or NUMBER | NUMBER (sec) | **`date.to_seconds.args`** / **`date.to_seconds`** |
| `from_seconds(n)` | NUMBER | STRING ISO **`…Z`** | **`date.from_seconds.args`** / **`date.from_seconds`** |
| `to_ms(x)` | STRING or NUMBER | NUMBER (ms) | **`date.to_ms.args`** / **`date.to_ms`** |
| `from_ms(n)` | NUMBER | STRING ISO **`…Z`** | **`date.from_ms.args`** / **`date.from_ms`** |
| `time_to_sec(t)` | STRING `HH:mm` / `HH:mm:ss` | NUMBER (0…86399) | **`date.time_to_sec.type`** / **`date.time_to_sec`** |
| `sec_to_time(n)` | NUMBER (0…86399) | STRING `HH:mm:ss` | **`date.sec_to_time.args`** / **`.range`** |

### Run configuration

| Call | Args | Returns | Panic (no modifier) |
|------|------|---------|---------------------|
| `run_offset(offset)` | STRING `±HH:MM` or **`Z`** | — (no bind) | **`date.run_offset.type`** / **`date.run_offset`** |

## Who does what

| Module | Role |
|--------|------|
| **`json.*`** | Transport JSON; datetime fields remain **STRING** |
| **`str.to_date` / `to_time` / `to_datetime`** | Fixed human profiles → canonical **STRING** |
| **`date.*`** | Parse, format, clock, epoch seconds, offset |

## Source layout

| File | Role |
|------|------|
| `src/lib/flat_date.c` | Parse/format core |
| `src/lib/mod_date.c` | Native handlers |
| `include/flat_date.h` | Shared date API |
| `include/flat_native.h` | IDs `FLAT_NATIVE_DATE_*` |

## Tests

**`test/cases/date/`** — format/parse/add/cmp/epoch + panic sub-reasons (`.src` / `.empty` / `.range` / `.type` / `.args` / `.mod`). See [test/README.md](../../test/README.md).

## Semantic details and edge cases

### `parse_auto` and numeric units

`parse_auto` returns an absolute Unix timestamp in **whole seconds UTC**. Negative Unix timestamps are supported for dates before 1970-01-01. ISO clock fields are range-checked (`HH` 00–23, `mm`/`ss` 00–59); a datetime time component requires `HH:mm`, with optional `:ss` and fractional seconds. Fractional seconds are accepted but discarded because the module stores whole seconds. Its accepted input families are:

- `now`, `+0`, and `-0` — the current instant (or `FLAT_DATE_NOW_SEC` when configured for a test run)
- relative modifiers such as `+2d`, `-3h`, or `+1month-2d`, anchored at the current instant
- ISO calendar days (`YYYY-MM-DD`) and ISO datetimes (`YYYY-MM-DDTHH:mm[:ss]`), optionally with an explicit `Z` or numeric offset
- numeric text or NUMBER values, interpreted as seconds unless the absolute magnitude is at least `100000000000`, in which case they are interpreted as milliseconds

Numeric inputs are converted to integer seconds by truncating the fractional part toward zero. The same seconds-versus-milliseconds threshold is used when a NUMBER is passed to `format`, `add`, `cmp`, or `to_seconds`.

Relative modifier units are `y`/`year`/`years`, `month`/`months`, `d`/`day`/`days`, `h`/`hour`/`hours`, `m`/`min`/`minute`/`minutes`, and `s`/`sec`/`second`/`seconds` (an omitted unit means seconds). Multiple signed modifiers may be concatenated. Each modifier requires a signed or unsigned integer amount after its sign; amounts are parsed with checked 64-bit arithmetic. Modifier text is not restricted to the former 128-byte temporary buffer. Values or calculations that overflow the supported integer/timestamp range are rejected. Month changes are calendar operations: if the target month has fewer days, the day is clamped to that month's last day. Year changes preserve the month/day fields and therefore can fail when that date does not exist in the target year (for example, adding one year to February 29 when the next year is not a leap year). Day/hour/minute/second changes are fixed-duration arithmetic.

```text
#main
  date.parse_auto('2024-01-31+1month') -> feb
  date.format(feb, 'YYYY-MM-DD') -> feb_day
  date.parse_auto('2024-01-31+1month+2d') -> later
  date.format(later, 'YYYY-MM-DD') -> later_day
  io.outln(feb_day)
  io.outln(later_day)
  OK
```

Expected calendar dates: `2024-02-29` and `2024-03-02` (2024 is a leap year).

### Strict `parse` is deliberately not `parse_auto`

`parse(src, fmt)` consumes exactly the tokens `YYYY`, `MM`, `DD`, `HH`, `mm`, and `ss`; every other format character must match the input literally. It does not interpret `Z` or numeric timezone suffixes, and it does not apply the run offset. If the pattern contains only time fields, the date defaults to `1970-01-01`; if it contains only date fields, the time defaults to midnight. Trailing input is rejected apart from trailing whitespace.

### Formatting and offsets

`format` scans known tokens longest-first; characters that do not begin a recognized token are copied literally. The `ISO` token is always UTC and emits milliseconds as `.000` because this module stores whole seconds. Ordinary calendar tokens use the configured run offset; tokens ending in `U` use UTC. `Z` emits the numeric offset in **minutes with the `getTimezoneOffset` sign convention** (UTC minus local), not an RFC 3339 string such as `+03:00`.

The run offset affects local-wall formatting and `today()`. It does not change the stored instant, `now()`, strict parsing, or explicit-offset ISO parsing. Only fixed offsets are supported; there is no IANA timezone database or daylight-saving transition logic.

### Conversion and arithmetic return types

- `add(NUMBER, modifier)` returns NUMBER seconds. `add(STRING, modifier)` returns a normalized ISO UTC STRING ending in `Z`; the original textual offset/format is not preserved.
- `from_seconds` and `from_ms` return normalized ISO UTC strings with whole-second precision.
- `to_ms` multiplies the normalized whole-second timestamp by 1000; it does not recover sub-second precision from a date string.
- `from_ms` truncates milliseconds to whole seconds toward zero before formatting.
- `cmp` compares normalized instants, so two strings with different offsets can compare equal.
- `time_to_sec` accepts `HH:mm` or `HH:mm:ss`; `sec_to_time` accepts only the integer range `0..86399`.

## Worked example — normalize offsets before comparing

```text
#main
  date.parse_auto('2026-09-30T12:00:00+03:00') -> local_noon
  date.parse_auto('2026-09-30T09:00:00Z') -> utc_morning
  date.cmp(local_noon, utc_morning) -> same
  io.outln(same)
  OK
```

The result is `0`: both strings represent the same instant.
