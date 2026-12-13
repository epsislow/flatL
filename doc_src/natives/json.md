# Native module `json`

**JSON text ↔ runtime values** (LIST, OBJECT, STRING, NUMBER, BOOL, **NULL**). **Core** — always linked into `flvm` / `flatl`; call `json.*` directly (no `use native json`).

Normative grammar, empty-input rules, and **`io.in_*`** pairing: [IO_COLLECTIONS.md](../IO_COLLECTIONS.md).  
Guide and examples: [LIST_OBJECT.md](../LIST_OBJECT.md).  
Line modifiers: [SPECIFICATION.md](../SPECIFICATION.md) §1.2.2.

Implementation: `src/lib/mod_json.c`, `src/common/value_json.c`.

## Calls

| Call | Input | Result | Panic (no modifier) |
|------|--------|--------|---------------------|
| `json.parse(s)` | JSON text (any top-level value) | Value; `""` → **NULL** | **`json.parse`** — invalid JSON (non-empty) |
| `json.parse_list(s)` | Array or **simple line** | LIST; `""` → `[]` | **`json.parse_list`** — invalid text |
| `json.parse_object(s)` | JSON object `{…}` | OBJECT; `""` → `{}` | **`json.parse_object`** — invalid or wrong shape |
| `json.parse_bools(s)` | JSON bool array or tokens | LIST of BOOL; `""` → `[]` | **`json.parse_bools`** — invalid tokens |
| `json.stringify(v)` | Any value | JSON STRING (OBJECT keys sorted) | **`json.stringify`** — value not serializable or buffer limit |
| `json.check(obj, expression)` | OBJECT or LIST, query STRING | BOOL; true when any resolved value matches | **`json.check`** — invalid arguments or query |
| `json.find(obj, expression, returnPath)` | OBJECT or LIST, query STRING, return-path STRING | LIST of extracted matching values | **`json.find`** — invalid arguments or query |
| `json.count(obj, expression)` | OBJECT or LIST, query STRING | NUMBER of matching contexts | **`json.count`** — invalid arguments or query |

Use **`?`** on a line to keep the previous binding when parse fails (former silent behavior).

**Datetimes:** JSON string values (e.g. `"2026-09-30T12:00:00Z"`) are ordinary **STRING**s after **`json.parse_object`** — no automatic date typing. Normalise with **`str.to_datetime`**, **`str.to_date`**, or **`date.parse_auto`** ([date.md](./date.md)).

**`json.parse("")`** → **NULL** (`null` keyword in programs). This differs from **`json.parse_object("")`** → `{}` and **`json.parse_list("")`** → `[]`.

**`io.in_list` / `io.in_object` / `io.in_bools`** read one stdin line then apply the matching parser; invalid input → **PANIC** `io.parse` (or **`io.in_list`**, etc. as native reason). Use **`?`** / **`~`** on those lines if needed. See [IO.md](../IO.md) and [io.md](./io.md).

## Function behavior

### `json.parse(s)`

Parses any valid top-level JSON value and returns its corresponding FlatL
value: OBJECT, LIST, STRING, NUMBER, BOOL or NULL. Empty input is a special
case and returns `null`; non-empty invalid JSON raises `json.parse`.

```flat
json.parse('{"ok":true,"count":3}') -> value
```

### `json.parse_list(s)`

Parses a JSON array into a LIST. It also accepts the documented simple-line
list input format used by `io.in_list`. Empty input returns `[]`; invalid input
raises `json.parse_list`.

### `json.parse_object(s)`

Parses a JSON object into an OBJECT. Empty input returns `{}`. A valid JSON
scalar or array is not accepted as an object and raises `json.parse_object`.

### `json.parse_bools(s)`

Parses a JSON boolean array or the supported simple boolean tokens into a
LIST of BOOL values. Empty input returns `[]`; invalid tokens raise
`json.parse_bools`. Token details are shared with `str.to_bool` and
`io.in_bools` in [str.md](./str.md) and [io.md](./io.md).

### `json.stringify(v)`

Serializes an existing FlatL value to JSON text. OBJECT keys are emitted in
sorted order for stable output. Unsupported values or output-buffer limits
raise `json.stringify`.

```flat
value = {"ok": true, "items": [1, 2]}
json.stringify(value) -> text
```

### `json.check(obj, expression)`

Evaluates a JSON Query expression against an OBJECT or LIST and returns BOOL.
It returns `true` when at least one resolved value satisfies the expression.
See the JSON Query section below for syntax and wildcard behavior.

### `json.find(obj, expression, returnPath)`

Evaluates a JSON Query expression and returns a LIST of extracted values for
matching contexts. `returnPath` chooses which value to return from each match;
`$` selects the complete source value and `@` selects the wildcard-associated
element.

### `json.count(obj, expression)`

Evaluates a JSON Query expression and returns the NUMBER of matching contexts.
It uses the same query syntax and matching rules as `json.check` and
`json.find`.

## Limits

The JSON parser and serializer support nesting up to **128 levels**. The native
wrapper stages input and output text in a **65,536-byte buffer**, so one JSON
text value is limited to **65,535 bytes** at this API boundary. Exceeding a
limit is reported through the corresponding `json.parse*` or `json.stringify`
panic; it is not silently truncated.

## JSON Query

`json.check`, `json.find` and `json.count` use the FlatL JSON Query expression language. It supports JSON paths, `[*]`, comparisons, inclusive `between ... to ...`, logical operators, string/list predicates, type checks and `len`.

```flatL
valid = json.check(data, "$.domainId is between 2 to 10 and $.name len > 4")
matches = json.find(data, "$.products[*].price between 40 to 60", "$.products[@]")
total = json.count(data, "$.products[*].price between 40 to 60")
```

Wildcard predicates use ANY semantics. In `json.find`'s third argument, `$` returns the complete source value when it matches, while `@` selects the element associated with a wildcard level (including nested levels).
Wildcard expansion buffers grow dynamically; nested queries are not silently truncated at 1,024 resolved values. If working memory cannot be allocated, the query fails rather than returning an incomplete result.

Full syntax, examples and semantics: [JSON Query — Find, Check and Count](../JSON_QUERY.md).

## Examples

```text
o = json.parse_object('{"ok":true}')
xs = json.parse_list('Mark, Joe')
? n = json.parse_list('[')
s = json.stringify(o)
io.outln(json.parse('null'))
```

```text
#main
  ~ json.parse_object('{') -> o   #.bad
  OK
#or.#main.bad
  io.outln('bad json')
  OK
```

## Related

- [io.md](./io.md) — `io.in_list`, `io.in_object`, `io.in_bools`  
- [obj.md](./obj.md) / [list.md](./list.md) — optional in-memory APIs  
- Tests: `test/cases/json/`, `test/cases/modifier/`
