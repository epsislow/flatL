# Stage1115 — List edge assign sugar (`[<]` / `[>]`)

## Status

**Implemented (assign + delete + negative indices).** Path engine (`flat_obj_path.c`), assign edge + delete sugar (`[<]-` / `[>]-` / `[i]-`, `OP_LIST_PATH_DELETE`), negative indices §1.2.6 (`flat_list_index_resolve` in `value_collection.c`, natives in `mod_list.c`), docs §1.2.4–1.2.6, suite **`list`** #6–#19.

## Goal

Let authors prepend or append to a LIST without spelling out `L.prepend` / `L.push` and manual reassignment on every edge case, including lists stored inside OBJECT fields:

```flat
xs[<] = first
xs[>] = last

stock.containers[<] = firstContainer
stock.locations[>] = lastLocation
```

Sugar applies only to **assign** (`=`). It does not add new runtime natives beyond reusing `list` and `obj` (`get` / `set2` or path helpers).

## Motivation

- **Ergonomics:** `L.push(xs, v) -> xs` is correct but noisy in transactional object state (`stock`, channel payloads, parsed JSON).
- **Consistency:** Same visual language as DBLM `'$.locations[>]'` without requiring LMDB or JSON text round-trips for heap objects.
- **COW clarity:** Compilers should desugar to explicit get → mutator → set2 so VM behavior matches documented OBJECT/LIST copy-on-write ([obj.md](../doc_src/natives/obj.md), [list.md](../doc_src/natives/list.md)).

## Surface syntax

| Form | Meaning |
|------|---------|
| `ident[<] = expr` | `L.prepend(ident, expr) -> ident` (rebind `ident`) |
| `ident[>] = expr` | `L.push(ident, expr) -> ident` |
| `path[<] = expr` | Prepend to LIST at expression path `path` (see below) |
| `path[>] = expr` | Append to LIST at expression path `path` |

**Path grammar** (assign LHS only):

- Start: a simple variable or assignable root (same roots accepted today for `obj.set2`).
- Segments: `.field` (identifier or quoted key, per existing expression-path rules), `[index]` with **numeric** index only in the prefix.
- **Final segment only:** `[<]` or `[>]` — not `[0]`, not chained after another list index in v1 (e.g. defer `matrix[2][>]`).

**Distinct from:**

- `xs[3] = v` — element **replace** (`L.set` / `set2` on scalar leaf), unchanged.
- `dblm.setPath(db, key, '$.xs[>]', jsonText)` — string JSON path with `$` root; different mechanism, same edge tokens.

**Out of scope (initial stage):**

- Read sugar: `x = xs[>]` (last element) — use `L.last` or a later stage.
- `delete` / edge removal on LIST (`[<]` / `[>]` on RHS of delete) — DBLM has `delPath`; heap lists keep `L.remove_at` / slice patterns.
- Path **STRING** argument to `obj.set(o, 'locations[>]', …)` — expression paths only; string paths still disallow `[index]` per [obj.md](../doc_src/natives/obj.md).
- Automatic creation of missing OBJECT properties or empty LIST containers.

## Semantics (aligned with Stage1029)

1. The value selected by the path **prefix** (everything before the final `[<]` / `[>]`) must exist at runtime and must be **LIST**. Otherwise panic (reuse or extend `obj.set2.path` / add `list.edge.type`).
2. The LIST is mutated with **`L.prepend`** or **`L.push`** (COW — new list value).
3. For **bare LIST variable** sugar, rebind that variable to the new list.
4. For **OBJECT expression path** sugar, write the new list back with **`obj.set2`** (or equivalent path write), producing a new OBJECT; **rebind the OBJECT root variable** referenced on the LHS (e.g. `stock.locations[>]` updates **`stock`**, not a separate `locations` binding unless the programmer assigned it earlier).

Intermediate OBJECT segments must exist and be OBJECT. No implicit `{}` or `[]` allocation.

## Phased delivery

| Phase | Scope | Rationale |
|-------|--------|-----------|
| **v1** | `ident[<] =` / `ident[>] =` on a LIST variable | Parser + assign lowering only; no path engine changes |
| **v2** | Single-field paths `obj.field[<]` / `obj.field[>]` | One `set2` after mutator; tests for COW |
| **v3** | General expression paths `a.b.c[>]` | Reuse `flat_path_get` / `flat_path_set2` ([flat_obj_path.c](../src/common/flat_obj_path.c)) with new final-segment tokens |

Phases may ship as one stage if path parsing is shared, but **tests and docs** should land per phase so regressions are localized.

## Desugaring (normative sketch)

### LIST variable

```text
xs[>] = v   ≡   xs = L.push(xs, v)
xs[<] = v   ≡   xs = L.prepend(xs, v)
```

Lowering may use arrow form if the surrounding block already uses `->` style; assign form must remain valid.

### OBJECT path `stock.locations[>] = v`

```text
__edgeT<n> = stock.locations          ; path get (LIST)
__edgeT<n+1> = L.push(__edgeT<n>, v)
stock = obj.set2(stock.locations, __edgeT<n+1>)   ; or path-internal write equivalent
```

Compiler-chosen temporaries `__edgeT*` follow the same hygiene rules as [Stage1063 guard sugar](stage1063-guard-native-comparison-sugar.md): unique per site, panic sites anchored to the user line.

Optional C helper (implementation choice): `flat_path_list_edge_set(coll, pool, vars, root, path, op_prepend|append, val)` shared by compiler builtin and future native-free fast path.

## Compile-time errors

| Condition | Error |
|-----------|--------|
| `[<]` / `[>]` not final segment | `syntax` / `assign.path.edge` |
| `[<]` / `[>]` on RHS or in guard without assign | Reject (not sugar) |
| LHS not assignable (literal, call result) | Existing assign rules |
| Root of path is LIST variable but uses `.field` before edge | Existing path rules |

Runtime panics mirror `list.prepend` / `list.push` / `obj.set2` failures.

## Tests

New suite **`list_edge_assign`** under `test/cases/` (or extend `list` + `obj` suites):

1. Empty and non-empty LIST variable prepend/append; COW — old binding unchanged.
2. `stock = { locations: [1,2] }; stock.locations[>] = 3` — `stock` updated, prior `stock` unchanged if aliasing tested.
3. Missing `locations` or wrong type → panic with stable subtype.
4. Nested path `warehouse.stock.containers[<] = c` (v3).
5. Ensure `xs[2] = 9` still uses index replace, not edge sugar (parser token distinction).
6. Negative: `xs[<]` without `=`, `list[>] = x` where `list` is not LIST.

Reference parity ideas from DBLM case #228 (prepend/append) but on in-memory values — no LMDB required.

## Documentation

- [SPECIFICATION.md](../doc_src/SPECIFICATION.md) — assign / path LHS subsection
- [natives/list.md](../doc_src/natives/list.md) — cross-link sugar vs `L.push` / `L.prepend`
- [natives/obj.md](../doc_src/natives/obj.md) — expression paths + edge final segment
- [TOOLCHAIN.md](../doc_src/TOOLCHAIN.md) — `run_tests list_edge_assign`
- Short note in [dblm.md](../doc_src/natives/dblm.md) pointing to heap-object sugar (notation only)

## Implementation touchpoints

| Area | Work |
|------|------|
| `src/common/parse.c` | Recognize `[<]` / `[>]` on assign LHS; distinguish from `<` operator |
| `src/common/compile.c` | Emit desugared assigns; panic site on user line |
| `src/common/flat_obj_path.c` | Optional: parse/apply edge segment on expression paths |
| `src/lib/mod_obj.c` | Only if a dedicated native wrapper is preferred over pure desugar |

Prefer **compile-only desugar** for v1–v2; add shared C path helper for v3 if duplication becomes costly.

## Boundaries

- No change to DBLM path syntax or Stage1029 behavior.
- No new LIST mutators; sugar always lowers to existing `prepend` / `push`.
- No `[<]` / `[>]` in `json.parse` paths or string `obj.set` paths in this stage.
- FB7 dense encoding: follow-up slice after FGIR assign lowering is stable (defer to FB7 backlog if needed).

## References

- [Stage1029 — DBLM JSON Path API](stage1029-dblm-json-path-api.md)
- [Stage1063 — Guard native-call comparison sugar](stage1063-guard-native-comparison-sugar.md) — desugar hygiene precedent