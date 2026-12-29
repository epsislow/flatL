# Native module `list`

**LIST** construction and access. **Optional** — declare before use:

```text
use native list with L
```

**Availability:** native ✅ · WASM ✅ (embedded; Linux may use `libflat_list.so`). Matrix: [README.md § WASM](./README.md#wasm-availability).

List literals **`[]`** and **`[1, 2, 3]`** in source remain the primary way to write lists; this module adds runtime helpers (replacing bootstrap **`__list_*__`** over time).

## Syntax

| Form | Example |
|------|---------|
| Arrow binding | `L.push(xs, v) -> ys` |
| Assign (same runtime) | `ys = L.push(xs, v)` |
| List literal | `xs = [1, 2]` or `xs = []` |
| Canonical name | `list.len(xs) -> n` |

Native calls on the **right-hand side** of **`=`** use the same handlers as **`->`** (including **`with`** aliases such as **`L.*`**).

## List edge assign (language sugar)

Assign lines may use **`[<]`** / **`[>]`** as the final path segment instead of calling **`L.prepend`** / **`L.push`** explicitly. See [SPECIFICATION.md](../SPECIFICATION.md) §1.2.4.

| Sugar | Equivalent (conceptual) |
|-------|------------------------|
| `xs[<] = v` | `xs = L.prepend(xs, v)` |
| `xs[>] = v` | `xs = L.push(xs, v)` |
| `doc.items[>] = v` | Append to LIST at **`doc.items`**; rebind OBJECT **`doc`** (COW) |

**Requirements:**

- The path must resolve to a **LIST** at runtime. **`x = 1`** then **`x[>] = 2`** is wrong and panics — initialize a list first, e.g. **`x = [1]`** then **`x[>] = 2`** → **`[1, 2]`**.
- Only **assign** (**`=`**); not read, not guard.
- **`[<]`** / **`[>]`** only at the **end** of the path (`stock.containers[<] = c`, not chained after another edge).

**Copy-on-write:** After **`xs[>] = v`**, any other variable still bound to the previous list value is unchanged. After **`stock.locations[>] = v`**, a saved copy of **`stock`** keeps the old **`locations`** list.

**Panics:** Same as the underlying mutators when the operand is not LIST (**`list.push.type`** / path **`obj.set.path`**), list caps (**`list.elems`** / **`list.full`**), or typed-slot mismatch (**`type.assign.*`**).

```text
use native list with L

#main
  xs = [10]
  xs[<] = 5
  xs[>] = 20
  L.get(xs, 0) -> head
  L.get(xs, 2) -> tail
  io.outln(head)
  io.outln(tail)
  OK
```

Nested OBJECT field (expression path assign — [natives/obj.md](./obj.md)):

```text
#main
  stock = { locations: [1] }
  stock.locations[>] = 2
  # stock is a new object; locations is [1, 2]
  OK
```

Notation matches DBLM **`dblm.setPath(..., '$.path[>]', ...)`** on stored JSON; heap sugar does not use LMDB.

## List path delete (language sugar)

Standalone lines (no **`=`**), path plus trailing **`-`** after **`]`**:

| Sugar | Effect |
|-------|--------|
| `xs[<]-` | Drop first element (like **`L.remove_at(xs, 0)`**) |
| `xs[>]-` | Drop last |
| `xs[i]-` | Drop at zero-based index **`i`** |
| `stock.locations[2]-` | Drop on nested field; **`stock`** rebound (COW) |

Equivalent to **`L.remove_at`** / **`L.splice`** plus **`obj.set2`** when the path includes OBJECT segments. Empty list or bad index → **`obj.path.index`**. Parallels **`dblm.delPath(..., '$.path[<]| [>]| [i]')`**.

```text
use native list with L

#main
  xs = [1, 2, 3]
  xs[<]-
  xs[>]-
  L.len(xs) -> n
  io.outln(n)
  OK
```

## Negative indices

Indices may be **negative** (count from the end). Applies to **path** segments (`xs[-1]`, `doc.items[-2] = v`, `xs[-1]-`) and to **`get`**, **`set`**, **`insert`**, **`remove_at`**, **`slice`**, and **`splice`**.

| Index | List `[10, 20, 30]` |
|-------|---------------------|
| `-1` | `30` (last) |
| `-2` | `20` |
| `-3` | `10` |

After normalization: element access must lie in **`[0, len)`**; **`insert`** / **`splice` start** may be **`len`** (append position). **`slice`** bounds wrap then clamp to **`[0, len]`** (half-open **`[start, end)`**). Empty list with **`-1`** → **`list.get.range`** (or **`obj.path.index`** on paths).

```text
#main
  xs = [1, 2, 3]
  L.get(xs, -1) -> tail
  stock = { locations: [10, 20] }
  stock.locations[-1] = 99
  OK
```

**`L.index_of`** returning **−1** means “not found”, not a negative list index.

## Copy-on-write

Mutators (**`push`**, **`prepend`**, **`insert`**, **`set`**, **`remove_at`**, **`slice`**, **`splice`**) return a **new** LIST. Older bindings keep the previous list until you reassign them or use the **`free(var)`** keyword.

**Memory:** LIST slots use **`bindCount`** and slot reuse (see [LANGUAGE_TYPES.md](../LANGUAGE_TYPES.md) §5–6). Reassigning **`xs = …`** releases the old list handle implicitly. Overflow → **PANIC** **`list.elems`** (per-list element cap) or **`list.full`** (live LIST slot cap).

## Line modifiers

Recoverable errors → **PANIC** **`list.<fn>`** by default; **`?`** / **`~`** per [SPECIFICATION.md](../SPECIFICATION.md) §1.2.2.

## Functions

Common suffixes: **`.args`** (arity/type of non-list args), **`.type`** (operand not LIST), **`.range`** (index OOB), plus **`list.elems`** / **`list.full`**.

| Call | Returns | Panic (no modifier) |
|------|---------|---------------------|
| `empty()` | LIST | **`list.empty.args`** / **`list.full`** |
| `pack(v1, v2, …)` | LIST | **`list.pack.args`** / **`list.full`** / **`list.elems`** |
| `push(list, val)` | LIST | **`list.push.type`** / **`.args`** / **`list.elems`** / **`list.full`** |
| `prepend(list, val)` | LIST | **`list.prepend.type`** / **`.args`** / **`list.elems`** / **`list.full`** |
| `insert(list, index, val)` | LIST | **`list.insert.type`** / **`.args`** / **`.range`** / **`list.elems`** / **`list.full`** |
| `set(list, index, val)` | LIST | **`list.set.type`** / **`.args`** / **`.range`** / **`list.full`** |
| `get(list, index)` | any | **`list.get.type`** / **`.args`** / **`.range`** (index may be negative) |
| `len(list)` | NUMBER | **`list.len.type`** |
| `index_of(list, val)` | NUMBER | **`list.index_of.type`** / **`.args`** (success may return **−1**) |
| `contains(list, val)` | BOOL | **`list.contains.type`** / **`.args`** |
| `remove_at(list, index)` | LIST | **`list.remove_at.type`** / **`.args`** / **`.range`** |
| `slice(list, start, end)` | LIST | **`list.slice.type`** / **`.args`** / **`list.full`** |
| `splice(list, start, count)` | LIST | **`list.splice.type`** / **`.args`** / **`list.full`** |
| `range(stop)` | LIST | **`list.range.args`** / **`list.elems`** / **`list.full`** |
| `range(start, stop)` | LIST | same |
| `range(start, stop, step)` | LIST | **`list.range.step`** when **`step == 0`**; else same |
| `repeat(n, value)` | LIST | **`list.repeat.args`** / **`list.elems`** / **`list.full`** |
| `is_rect(list)` | BOOL | **`list.shape`** — bad operand; walk/stamp § AM-RECT-MD |
| `dims(list)` | LIST | **`type.list.not_rect`** dacă !rect; else lungimi pe axe |
| `rank(list)` | NUMBER | 0 dacă !rect; altfel 1=vector, 2=matrix, … |
| `is_matrix(list)` | BOOL | rect + rank 2 + numeric omogen |
| `is_vector(list)` | BOOL | rect + rank 1 + numeric omogen |
| `values_to(list ; "type all\\any")` | LIST | Requires a tag with a target type (`u8`…`f64`, `b`, `tN`/`t255`) and mode `all` or `any`. Converts leaves in a LIST tree (rank ≤4) while preserving its nested structure through copy-on-write. **`all`:** the first unconvertible leaf fails with `type.list.values_to.fail`. **`any`:** converts eligible leaves and preserves ineligible ones; zero successful conversions fails with `type.list.values_to.none`. A non-LIST operand fails with `type.list.values_to.not_list`. |
| `sort(list ; asc\|desc?)` | LIST | Copy-on-write sort of one LIST. Default **`asc`**. Stable for equal keys. Comparable elements: **`null`**, **`bool`**, **`NUMBER`**, **`STRING`** (homogeneous tags only). Mixed or non-comparable types → **`list.sort.incompatible`**. NaN → **`list.sort.incompatible`**. |
| `sort_multi(col1, col2, … ; asc\|desc?)` | LIST | At least **two** LIST columns, same length; sort key is always **`col1`**. Returns a LIST of LISTs in argument order (`cols[0]` = sorted key column, `cols[1]`… realigned). Length mismatch → **`list.sort_multi.len`**. |
| `sort_rows(rows, field ; asc\|desc?)` | LIST | **`rows`**: LIST of OBJECT. **`field`**: root field name only (simple identifier / string literal, no path). Missing field → **`list.sort_rows.field`**. Non-OBJECT row → **`list.sort_rows.type`**. Sort key rules as **`sort`**. |

Shape metadata: a typed assignment or typed list literal may stamp the `list_id`; otherwise the runtime walks the nested list and memoizes the result by list ID. A copy-on-write mutator (`push`, etc.) creates a new list ID without the old stamp, so the new list is walked when a shape query first needs its dimensions.

**`range`** follows Python-style half-open bounds (same spirit as **`list.slice`**). Element count is limited by the active per-program **`@list:maxElements`** setting; without an override, the default is **`FLAT_LIST_MAX_ELEMS` (1024)**. The generated elements are NUMBER values. The `range` arguments themselves must be whole-number NUMBER values. The configured limit is applied by the LIST operations that create or transform elements.

Native handlers copy the call operand text (`ctx->inner`) onto the **heap** before splitting arguments (no variable-length stack buffers). **`list.pack`** counts top-level operands against **`flat_coll_limit_list_elems`** (from `@list:maxElements` / PLMT) **before** split/parse; too many operands → **`list.elems`**. Parse/build failures set **`list.pack.args`** / **`list.full`** / **`list.elems`** explicitly (no generic fallback that masks an earlier reason).

**`repeat`** does not deep-clone LIST/OBJECT internals beyond normal LIST construction (same element **`FlatValue`** repeated **`n`** times).

Elements may be any value type (not only numbers).

### `values_to` (tag)

```text
L.values_to(G ; "f64 all") -> M    # STRING→AM-NUM pe toate frunzele
L.values_to(row ; "f64 any") -> row # păstrează neconvertibile (ex. OBJECT)
```

### `sort` / `sort_multi` / `sort_rows` (tag)

Optional tag section: bare **`asc`** (default) or **`desc`**.

```text
use native list with L

#main
  L.sort([3, 1, 2]) -> xs
  L.sort([3, 1, 2] ; desc) -> ys
  L.sort_multi([30, 10], ['c', 'a'], [3, 1]) -> cols
  L.get(cols, 1) -> names
  rows = [{n: 'Bo', a: 20}, {n: 'Ana', a: 30}]
  L.sort_rows(rows, 'a') -> sorted
  OK
```

**`sort_multi`** returns one LIST; use **`L.get(cols, i)`** or path **`cols[i]`** for each column. There is no multi-bind on **`->`** in the language today.

Debug: `FLAT_LIST_DEBUG=1` pe `flvm` → trace walk pe stderr (`[list] …`).

### Example

```text
use native list with L

#main
  L.pack(2, 3) -> xs
  L.prepend(xs, 1) -> ys
  ys = L.push(ys, 4)
  L.set(ys, 1, 99) -> zs
  L.contains(zs, 99) -> ok
  io.outln(ok)
  OK
```

**`range`** / **`repeat`**:

```text
use native list with L
use native math with m

#main
  L.range(5) -> a
  L.range(2, 5) -> b
  L.range(0, 10, 2) -> c
  m.sum(a) -> sa
  L.len(b) -> lb
  L.repeat(3, 0) -> zeros
  io.outln(sa)
  io.outln(lb)
  io.outln(c)
  io.outln(zeros)
  OK
```

Use with **`math`**: `m.sum(L.pack(a, b, c))` or `m.sum(L.range(1, 11))` when you do not use a literal `[a, b, c]`.

There is **no** `unpack` in v2.5; spread at call sites is a future language feature.

## Source layout

| File | Role |
|------|------|
| `src/lib/mod_list.c` | Handlers |
| `src/lib/plugin_list_entry.c` | Plugin entry |
| `src/common/value_collection.c` | COW list helpers |
| `include/flat_native.h` | IDs `FLAT_NATIVE_LIST_*` |

Build: **`bin/libflat_list.so`** on Unix (`make all`).

## Index, range, and copy semantics

All list indexes are **zero-based**. The handlers convert NUMBER indexes to C integer indexes by truncating the fractional part toward zero; they do not require an integral NUMBER for `get`, `set`, `insert`, `remove_at`, `slice`, or `splice`. For predictable code, pass whole-number indexes. Negative indexes are not interpreted from the end of the list.

| Operation | Valid bounds | Result |
|-----------|--------------|--------|
| `get(list, i)` | `0 <= i < len` | Element at `i` |
| `set(list, i, value)` | `0 <= i < len` | New list with element replaced |
| `insert(list, i, value)` | `0 <= i <= len` | New list with value inserted before `i`; `len` appends |
| `remove_at(list, i)` | `0 <= i < len` | New list without element `i` |
| `slice(list, start, end)` | `0 <= start <= end <= len` | New list containing `[start, end)` |
| `splice(list, start, count)` | `0 <= start`, `count >= 0`, and `start + count <= len` | New list with that segment removed; it does **not** return the removed segment |

`range` differs from the index-taking functions: its `start`, `stop`, and optional `step` must be whole-number NUMBER values. The stop value is excluded. A positive step with `start >= stop`, or a negative step with `start <= stop`, produces an empty list. A zero step is an error. Negative steps are supported.

`repeat(n, value)` repeats the same `FlatValue` value `n` times. It constructs a new outer LIST, but it does not recursively deep-clone nested LIST or OBJECT values; nested collection values retain their normal shared/COW semantics.

## Shape queries

Shape queries inspect rectangular nesting, independently of whether a list was explicitly typed. `is_rect` reports whether all branches have a consistent rectangular shape. `dims` returns one length per dimension and errors on a ragged/non-rectangular list. `rank` returns zero for a non-rectangular list and otherwise the number of dimensions. `is_vector` and `is_matrix` additionally require numeric homogeneous leaves; a rectangular list of STRINGs is not a numeric vector or matrix.

Typed-list shape metadata can be stamped by typed assignments/literals. Untyped or newly COW-mutated lists may need a shape walk before the runtime can answer a shape query; the result is still based on the current list contents.

## Worked example — splice removes a segment

```text
use native list with L

#main
  original = [10, 20, 30, 40, 50]
  L.slice(original, 1, 4) -> middle
  L.splice(original, 1, 3) -> remaining
  io.outln(middle)
  io.outln(remaining)
  io.outln(original)
  OK
```

`middle` is `[20, 30, 40]`; `remaining` is `[10, 50]`; `original` remains unchanged because these operations use copy-on-write.
