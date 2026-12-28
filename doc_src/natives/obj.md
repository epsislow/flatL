# Native module `obj`

**OBJECT** construction and field access. **Optional** — declare before use:

```text
use native obj with O
```

Object literals **`{ qty: 3, name: 'x' }`** work **without** this line; only **`obj.*`** calls require the declaration (same pattern as **`list`**).

## Syntax

| Form | Example |
|------|---------|
| Arrow binding | `obj.set(o, 'k', v) -> o2` |
| Assign | `v = obj.get(o, 'k')` |
| Literal | `o = { id: 1, label: 'x' }` |
| Alias | `O.get(o, 'id')` when using `use native obj with O` |

Native calls on the **right-hand side** of **`=`** use the same handlers as **`->`**.

Commas inside quoted strings in argument lists are **not** argument separators (same rules as **`str.*`** / **`list.*`**).

## Copy-on-write

**`set`** and **`remove`** return a **new** OBJECT. Older bindings keep the previous object until reassigned or **`free(var)`**.

**`get`**, **`has`**, **`len`**, **`keys`**, **`values`** do not mutate the input object.

## Line modifiers and errors

See [SPECIFICATION.md](../SPECIFICATION.md) §1.2.2. Recoverable failures → **PANIC** with reason **`obj.<fn>`** unless the line has **`?`** (silent, no bind) or **`~`** (**`#or.*`**).

Use **`obj.has(o, 'key')`** before **`get`** when you want a guard instead of panic/`#or`.

### Example — missing key with **`?`**

```text
use native obj with O

#main
  o = { ok: true }
  sentinel = 42
  ? O.get(o, 'missing') -> sentinel
  io.outln(sentinel)
  OK
```

Prints **`42`** — **`sentinel`** was not updated.

## Functions (v1)

| Call | Returns | Panic (no modifier) |
|------|---------|---------------------|
| `empty()` | OBJECT | **`obj.empty.args`** / **`obj.full`** |
| `get(obj, pathString)` | any | **`obj.get.type`** / **`.args`** / **`obj.get.missing`** / **`obj.path.syntax`** / **`obj.get.arg`** |
| `set(obj, pathString, val)` | OBJECT | **`obj.set.type`** / **`.args`** / **`obj.set.path`** / **`obj.set.arg`** / **`obj.full`** |
| `has(obj, pathString)` | BOOL | **`obj.has.type`** / **`.args`** / **`obj.has.arg`** — missing path → **`false`** |
| `len(obj)` | NUMBER | **`obj.len.type`** |
| `remove(obj, pathString)` | OBJECT | **`obj.remove.type`** / **`.args`** / **`obj.remove.path`** — missing leaf → copy, no panic |
| `keys(obj)` | LIST | **`obj.keys.type`** |
| `values(obj)` | LIST | **`obj.values.type`** |
| `from_kvs(keys, values)` | OBJECT | **`obj.from_kvs.args`** / **`obj.from_kvs.type`** / **`obj.from_kvs.len`** / **`obj.from_kvs.key`** / **`obj.from_kvs.duplicate`** / **`obj.full`** |
| `set2(pathExpr, val)` | OBJECT | **`obj.set2.args`** / **`obj.set2.root`** / **`obj.set2.path`** |

### Path argument (STRING) — `get` / `set` / `has` / `remove`

Argument 2 is always a **STRING value** (literal or variable), then parsed as a **path DSL**:

- Segments separated by **`.`** outside quotes: `'user.contact'`
- One segment: **`ident`** or **quoted** key name: `'stocks'`, `'user."contact.name"'`
- **No trim** — spaces inside the path string → **`obj.path.syntax`**
- **No `[index]`** in path strings — use **`set2`** or expression paths for lists

```text
O.get(o, 'qty')
path = 'user."contact.name"'
O.set(o, path, 'Bob') -> o
O.get(o, path) -> x
```

**Bare identifier** as arg 2 (`O.get(o, stocks)`) means the **variable** `stocks` (must hold STRING path), **not** a field named `stocks`. Field → **`O.get(o, 'stocks')`**.

### Expression paths (read / `set2`)

In assign RHS and native arguments:

```text
o.qty
o.stocks[2].qty
myList[idx]
accounts.user."contact.name"
```

- **OBJECT** → **`.segment`** (ident or quoted key)
- **LIST** → **`[index]`** (0-based; index **NUMBER**, fractional → **floor**), or assign-only edge **`[<]`** / **`[>]`** on the final segment (prepend/append — [SPECIFICATION.md](../SPECIFICATION.md) §1.2.4, [natives/list.md](./list.md) § List edge assign)
- **`O.set2(o.stocks[2].qty, 9) -> o`** — root must be **OBJECT** (`obj.set2.root` if root is LIST)
- **`stock.locations[>] = v`** — same path engine as **`set2`**; updates **`stock`**, not a separate **`locations`** binding
- **`stock.locations[>]-`** / **`[<]-`** / **`[i]-`** — list delete sugar ([SPECIFICATION.md](../SPECIFICATION.md) §1.2.5)
- **`stock.locations[-1]`** / **`[-1] = v`** / **`[-1]-`** — negative list index (§1.2.6; see [list.md](./list.md))

### Example — nested path STRING

```text
use native obj with O

#main
  o = {}
  O.set(o, 'user."contact.name"', 'Bob') -> o
  O.get(o, 'user."contact.name"') -> name
  io.outln(name)
  OK
```

### Example — COW and fields

```text
use native obj with O

#main
  o = { qty: 3, name: 'box' }
  O.get(o, 'qty') -> q
  O.set(o, 'qty', 5) -> o2
  O.get(o2, 'qty') -> q2
  io.outln(q)
  io.outln(q2)
  OK
```

### Example — keys / values

```text
use native obj with O
use native list with L

#main
  o = { first: 10, second: 20 }
  O.keys(o) -> ks
  O.values(o) -> vs
  L.len(ks) -> n
  io.outln(n)
  io.outln(ks)
  io.outln(vs)
  OK
```

### `from_kvs` — zip header strings with values

Builds a new OBJECT from two LISTs of equal length. Every element of **`keys`** must be a **STRING** (inline or ref); anything else → **`obj.from_kvs.key`**. Empty or too-long key names → **`obj.from_kvs.key`**. Duplicate keys → **`obj.from_kvs.duplicate`**. Length mismatch → **`obj.from_kvs.len`**. Values may be any type.

```text
use native obj with O

#main
  headers = ['a', 'b', 'c', 'd']
  values = [1, 'x', true, null]
  O.from_kvs(headers, values) -> payload
  O.get(payload, 'b') -> x
  io.outln(x)
  OK
```

## Limits

The default limits are shown below. A program can override the per-object field count and live OBJECT count in its file header with **`@obj:maxFields`** and **`@obj:maxLive`** (positive integer or **`-1`** for no FlatL-level cap). The key-name byte limit remains fixed.

| Limit | Default | Override |
|-------|---------|----------|
| Keys per object | 128 (`FLAT_OBJ_MAX_KEYS`) | `@obj:maxFields` |
| Key name bytes | 127 (`FLAT_OBJ_KEY_MAX`) | — |
| Live OBJECT slots | 256 (`FLAT_COLL_MAX_OBJECTS`) | `@obj:maxLive` |

See [LANGUAGE_TYPES.md](../LANGUAGE_TYPES.md) §5 for all per-program pool limits and their scope. Some native APIs may retain additional fixed-size limits even when the core OBJECT pool limit is raised.

See [LANGUAGE_TYPES.md](../LANGUAGE_TYPES.md) §5 for **`bindCount`** and **`free(var)`**.

## Related APIs

| API | Role |
|-----|------|
| **`json.parse_object` / `json.stringify`** | JSON text ↔ values ([IO_COLLECTIONS.md](../IO_COLLECTIONS.md)) |
| **`io.in_object`** | Read object from stdin |
| **`mem.object_*`** | Pool introspection |

VM helpers **`__obj__`**, **`__obj_get__`**, **`__obj_set__`** are **removed** — use **`obj.*`**.

## Runtime

Plugin: **`bin/libflat_obj.so`** (module id **`obj`**). Search path: [natives/README.md](./README.md) ( **`FLAT_NATIVE_PATH`**, VM directory, **`bin/`**).

| File | Role |
|------|------|
| `src/lib/mod_obj.c` | Handlers |
| `src/lib/plugin_obj_entry.c` | Plugin entry |
| `src/common/value_collection.c` | `flat_obj_*`, COW |
| `src/common/flat_obj_path.c` | Path STRING parse, suffix read, **`set2`** |

## PANIC sub-reasons (path)

| Sub-reason | Typical cause |
|------------|----------------|
| `obj.path.syntax` | Path STRING gol / invalid |
| `obj.get.arg` / `obj.set.arg` / `obj.has.arg` | Arg path not STRING |
| `obj.get.type` / `obj.len.type` / … | Root operand not OBJECT |
| `obj.get.missing` | Missing segment on **`get`** (without `?`/`~`) |
| `obj.path.type` | `.` on LIST, `[` on OBJECT, etc. |
| `obj.set.path` | Wrong type on **`set`** / **`set2`** write |
| `obj.set2.root` | **`set2`** primary not OBJECT |
| `obj.remove.path` | Wrong type on **`remove`** path |
| `obj.full` | OBJECT / LIST pool exhausted on COW |

With **`?`** / **`~`**, missing **`get`** behaves like before (silent / `#or`).

## Tests

**`test/cases/obj/`** — paths, **`set2`**, expression suffix, **`foreach(o.field, …)`**, literal list **`foreach`**.  
**`test/cases/math/030_calc_obj_path`** — **`math.calc`** with object paths.

## Nested-path mutation and ordering details

`set(obj, path, value)` creates missing intermediate OBJECT nodes as needed. For example, setting `account.profile.name` on an object without `account` creates the missing OBJECT chain. If an intermediate segment already exists but its value is not an OBJECT, the write fails with a path-type error; the runtime does not replace that existing scalar/list automatically.

`has(obj, path)` returns `false` when a segment is missing or when traversal cannot continue through a non-OBJECT value. `get(obj, path)` instead fails when the path cannot be resolved. `remove(obj, path)` returns a copy unchanged when the leaf is missing; if a parent segment is missing, it likewise returns an unchanged copy. A non-OBJECT intermediate value is an error for nested removal.

OBJECT entries retain insertion order:

- `keys` and `values` return lists in the same order as the object's entries.
- Setting an existing key replaces its value without moving the key to a new position.
- Adding a new key appends it to the end.
- Removing a key preserves the relative order of the remaining entries.

This is the current runtime behavior; code that serializes objects for external protocols should still rely on the documented serialization contract of that protocol rather than treating insertion order as a universal JSON semantic guarantee.

### Path grammar limits

Path STRINGs are a separate small grammar, not general FlatL expressions. A path is one or more identifier or quoted-key segments separated by dots. Whitespace anywhere in the path STRING is rejected. Quoted segments do not define an escape syntax, and list indexes such as `[0]` are not accepted in path STRINGs. Use expression paths (`obj.field[0]`) for list traversal and `set2` for expression-path writes.

## Worked example — create nested objects and preserve old bindings

```text
use native obj with O

#main
  original = { id: 7 }
  O.set(original, 'account.profile.name', 'Ada') -> updated
  O.keys(updated) -> names
  O.get(updated, 'account.profile.name') -> name
  io.outln(name)
  io.outln(original)
  io.outln(updated)
  OK
```

`updated` contains the newly created nested OBJECT chain. `original` still contains only `id`, because `set` returns a copy-on-write result.
