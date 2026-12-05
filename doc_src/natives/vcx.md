# Native module `vcx`

**Variable contexts (VCX)** — multiple isolated variable storages at runtime, selected with **`vcx.set`**. **Optional** plugin (not core):

```text
use native vcx with V
```

Compile-time variable **names** remain program-wide (no lexical scope). VCX duplicates **values** per context ID, not names.

## User functions (`def`)

**VCX is the runtime model behind user `def` functions:** call contexts (**instr** / **callee**), parameter bind, and return copy. You do not call all of these APIs by hand for every `def` — executors (`blocks/executor.fl` or `blocks/native-exec.fl`) and call lowering do it — but the implementation is still **`vcx`**.

**Per-file declaration:** any **`.fl` file** that contains **`def`** definitions and **call sites** in blocks defined in that file needs **`use native vcx`** in **that file’s header** when **`func:callVM 0`** is in effect (default). Imported modules keep their own declarations; linking does **not** grant your entry blocks the importer’s alias.

**Strategy A (desugar):** `flc` expands each `def` call into a sequence of **`vcx`** native calls **in the caller’s block** in that same file, then `call`s the **`func:executor`** block. Generated calls use your declared qualifier: alias from **`use native vcx with …`**, or **`vcx.`** if you declared **`use native vcx`** without `with`.

**Strategy B (`func:callVM 1`):** the VM prepares instr VCX in C (`OP_CALL_FUNCTION`); entry files often omit `use native vcx` unless your own source calls `vcx` / your alias.

**Executors:** `blocks/executor.fl` uses **`V.*`** throughout and must declare `use native vcx` in that file. `blocks/native-exec.fl` uses the optional **`executor`** native (`E.*`) for scope setup but still relies on VCX at runtime for `def` calls.

Full contract: [USER_FUNCTIONS.md](../USER_FUNCTIONS.md) (`func:executor`, `func:callVM`, unique vs global).

**Concurrent contexts:** at most **`FLAT_VCX_MAX_CONTEXTS` (64)** including global (ID **1**). Further **`V.create`** → PANIC **`vcx.create.limit`**. **`V.destroy(ctx)`** frees a non-global context and its values so the slot can be reused by a later **`create`**.

## Quick example

```text
use native vcx with V

#main
  globalCtx = V.current()
  user = 'John'
  scratchCtx = V.create(20)
  V.set(scratchCtx)
  user = 'Alice'
  V.set(1)
  io.outln(user)
  OK
```

Output: **`John`**.

## Runnable examples

- [`examples/vcx_context.fl`](../../examples/vcx_context.fl) — copies selected values into an auto-growing scratch context, mutates the scratch copy, switches back to global storage, and destroys the scratch context.
- [`examples/vcx_schema_policy.fl`](../../examples/vcx_schema_policy.fl) — enables dynamic schema binding only for the `<stock>` schema in the global context.

Both examples are also included in `docs/fleditor_site/examples/` and the FLEditor example manifest.

## Syntax

| Form | Example |
|------|---------|
| Arrow binding | `V.current() -> activeId` |
| Assign | `scratch = V.create(20)` |
| `set` with literal context | `V.set(1)` (global) |

**Context IDs** in arguments are **NUMBER** expressions: literals (**`1`** = global), variables holding an ID returned by **`create`**, or **`current()`**. Splitting on **top-level commas** matches other natives (commas inside quoted strings do not split).

With **`use native vcx with V`**, examples use the alias **`V.*`**; the full names are **`vcx.*`** (e.g. **`vcx.varsCopy`**, **`vcx.hasVar`**).

**IDs in variables:** a value stored as **`scratchCtx`** exists in whatever context was **active when that variable was bound**. After **`V.set`**, use a **literal** such as **`1`** or **`V.var(otherCtx, 'name')`** to read from another storage without guessing which slot holds the ID.

## Function reference

| Call | Arguments | Returns | Panic (no modifier) |
|------|-----------|---------|---------------------|
| **`V.current()`** | — | NUMBER — active context ID (global is **1**) | **`vcx.current`** — no VCX runtime |
| **`V.isactive(ctx)`** | **`ctx`** — context ID (usually an **id you already hold**, not **`current()`**) | BOOL — **`true`** iff **`ctx`** equals the active context | **`vcx.isactive.arg`**, **`vcx.isactive.ctx`** |
| **`V.set(ctx)`** | **`ctx`** — context ID | — | **`vcx.set.arg`**, **`vcx.set.invalid`** |
| **`V.create(capacity)`** | **`capacity`** — positive **whole** NUMBER (≥ 1) | NUMBER — new context ID (does **not** switch active); **fixed** capacity | **`vcx.create.arg`**, **`vcx.create`**, **`vcx.create.limit`** |
| **`V.createAuto(seed?)`** | optional **`seed`** — initial capacity (≥ 1); omitted or **`0`** → **4** | NUMBER — new **auto-grow** context ID | **`vcx.createAuto.arg`**, **`vcx.createAuto`**, **`vcx.createAuto.limit`**, **`vcx.auto.limit`**, **`vcx.auto.alloc`** |
| **`V.var(srcCtx, name)`** | **`srcCtx`** — ID; **`name`** — STRING (literal or variable holding name) | any value (deep copy from **`srcCtx`**) | **`vcx.var.arg`**, **`vcx.var.missing`**, **`vcx.var.copy`** |
| **`V.hasVar(ctx, name)`** | **`ctx`** — ID; **`name`** — STRING | BOOL | **`vcx.hasVar.arg`**, **`vcx.hasVar.ctx`** |
| **`V.varsCopy(src, dst)`** | two context IDs | — | **`vcx.varsCopy.arg`**, **`vcx.varsCopy`** (e.g. capacity / copy) |
| **`V.varsCopyLike(src, dst, pattern)`** | two IDs; **`pattern`** — STRING glob | — | **`vcx.varsCopyLike.arg`**, **`vcx.varsCopyLike.pattern`**, **`vcx.varsCopyLike`** |
| **`V.varsUsed(ctx)`** | context ID | NUMBER — bound names in that context | **`vcx.varsUsed.arg`**, **`vcx.varsUsed.ctx`** |
| **`V.varsAvail(ctx)`** | context ID | NUMBER — **`varsMax − varsUsed`** | **`vcx.varsAvail.arg`**, **`vcx.varsAvail.ctx`** |
| **`V.varsMax(ctx)`** | context ID | NUMBER — **capacity** of that context | **`vcx.varsMax.arg`**, **`vcx.varsMax.ctx`** |
| **`V.destroy(ctx)`** | context ID (not global) | — | **`vcx.destroy.arg`**, **`vcx.destroy.global`**, **`vcx.destroy.isactive`**, **`vcx.destroy.notfound`** |
| **`V.dSchemaAllow(ctx, allow)`** | context ID; NUMBER exactly **`0`** or **`1`** | — | **`vcx.dSchemaAllow.arg`**, **`vcx.dSchemaAllow.invalid`** |
| **`V.dSchemaList(ctx, list)`** | context ID; LIST of schema-name STRINGs | — | **`vcx.dSchemaList.arg`**, **`.invalid`**, **`.limit`**, **`.entry`** |
| **`V.varsCopyByNames(src, dst, srcNames, dstNames)`** | two IDs; two **LIST**s of **STRING** names | — | **`vcx.varsCopyByNames.arg`**, **`.list`**, **`.length`**, **`.name`**, **`.ctx`**, **`.missing`**, **`.capacity`**, **`.copy`** |
| **`V.callInstr()`** | — | NUMBER — **instr VCX** for the innermost pending **`OP_CALL_FUNCTION`** frame (used by `blocks/executor.fl`; strategy A falls back to **`__call_instr_vcx`**) | **`vcx.callInstr`** |
| **`V.bindCallParams(instrCtx, dstCtx)`** | **`instrCtx`** — call-instruction VCX; **`dstCtx`** — callee VCX | — | Binds the current function call's positional source values to the callee's declared parameter names using bytecode metadata; **`vcx.bindCallParams.*`** |
| **`V.copyCallReturn(srcCtx, dstCtx, instrCtx)`** | **`srcCtx`** — callee VCX; **`dstCtx`** — destination/caller VCX; **`instrCtx`** — call-instruction VCX | — | Copies the callee's declared return value(s) to the caller's requested return variable(s); **`vcx.copyCallReturn.*`** |

### Low-level function-call helpers: `bindCallParams` and `copyCallReturn`

These two functions are public native entries because the FlatL executor
implementation uses them, but they are **advanced executor-building
primitives**, not ordinary application APIs. Prefer `def` with the standard
executor blocks (`blocks/executor.fl` or `blocks/native-exec.fl`) unless you
are implementing a custom function-call executor.

- `V.bindCallParams(instrCtx, dstCtx)` reads the pending function metadata from
  the instruction VCX, resolves the declared source and destination parameter
  names, and deep-copies each argument into the callee context. It also applies
  the callee's declared parameter and return-slot type metadata. The parameter
  lists must match the bytecode function signature.
- `V.copyCallReturn(srcCtx, dstCtx, instrCtx)` reads the return-variable
  metadata from the same instruction VCX and copies the callee's return value
  or multiple return values into the caller's destination variables. Typed
  return declarations are preserved during the copy.

Both calls require a valid pending function-call instruction context and
metadata produced by the VM's function-call lowering. Passing arbitrary VCX
IDs or calling them outside that matching call frame is not a supported way
to copy arbitrary variables; use `V.varsCopy()` or `V.varsCopyByNames()` for
general-purpose context copying instead.

**`varsCopy` / `varsCopyLike`:** deep copy of **values** into **`dst`** (atomic for the operation). **`src == dst`** is a no-op for **`varsCopy`**. **`varsCopyLike`** applies a byte-oriented glob to **variable names** only (`*` = any byte sequence, `?` = exactly one byte), case-sensitive, **whole** name match. There are no character classes or escape syntax; the pattern must be nonempty and fit the native argument buffer.

**`varsCopyByNames`:** for each index `i`, copies **`src[srcNames[i]]`** → **`dst[dstNames[i]]`** (deep copy, same rules as **`varsCopy`**). **`srcNames`** and **`dstNames`** must be **LIST** values of the **same length**; every element must be a non-empty **STRING** that is a valid variable name (not `null` / `true` / `false`). Missing source name → PANIC. If **`dst`** is a **fixed** `create(N)` context and would overflow, PANIC **`vcx.varsCopyByNames.capacity`** (rolls back **`dst`**). If **`dst`** is **`createAuto`**, capacity grows (up to **`FLAT_MAX_VARS`**) before writes. **`n == 0`** (empty lists) is a no-op.

**`destroy`:** releases all values in the context, frees its storage, and removes it from the runtime. **Global (ID 1)** cannot be destroyed. The **active** context cannot be destroyed — **`V.set`** elsewhere first (e.g. back to global). Unknown or already destroyed ID → **`vcx.destroy.notfound`**. Destroy does not change **`V.current()`** unless you destroyed a context that was not active (active unchanged).

**`isactive` vs `current`:** **`V.current()`** returns the active context ID — that id is active **by definition**. Use **`isactive`** when you have **another** id (saved from **`create`**, global **`1`**, **`calleVcx`**, …) and want **`true`/`false`** without comparing numbers yourself. **`V.isactive(V.current())`** is always **`true`** when the runtime exists; do not use it in executors — pass the **foreign** id instead.

Typical checks: **`V.isactive(1)`** while running inside a scratch context (expect **`false`**); **`V.isactive(savedScratch)`** while still on global (expect **`false`**) before **`V.set(savedScratch)`**. The id expression must be readable in the **current** storage (see **`set`** / **`destroy`**): a name bound only in global is not visible after **`V.set(scratch)`**.

### `destroy` + `varsCopyByNames` example

```text
use native vcx with V

#main
  user = 'Ada'
  scratch = V.create(10)
  V.varsCopyByNames(1, scratch, ['user'], ['who'])
  V.set(scratch)
  io.outln(who)
  V.set(1)
  V.destroy(scratch)
  OK
```

Call **`varsCopyByNames`** from a context where context **ID variables** (e.g. `src`, `dst`) are bound — typically **global (1)** after **`V.set(1)`**, not from inside an isolated scratch context that does not hold those IDs.

## `var_slots` (compile) vs context **capacity** (runtime)

At **compile** time, `flc` scans the whole program and counts **distinct bind names** (assign LHS, `io`/`call` bind targets, `foreach`/`for` item vars, …). That count is written into the `.fb` as **`var_slots`** (≤ `FLAT_MAX_VARS`). It is **fixed for one compiled program** — it does **not** grow when you bind more values at runtime.

| Context | Capacity (`varsMax` / `mem.vars_max` when active) |
|---------|---------------------------------------------------|
| **Global** (ID **1**) | **`var_slots`** from bytecode (fixed) |
| **`create(N)`** | **`N`** (fixed for that ID) |
| **`createAuto(seed?)`** | starts at **seed** (default **4**); **grows** when new names are bound or copies need space, max **`FLAT_MAX_VARS`** — while capacity is **under 2048**, each step **doubles**; from **2048** upward, each step adds **2048** slots (see `FLAT_VCX_AUTO_GROW_*` in `flat_vcx.h`) |

Example: only `globalCtx`, `user`, `scratchCtx` in source → **`var_slots = 3`**, global **`mem.vars_max() = 3`**. After **`V.create(20)`** and **`V.set(scratchCtx)`**, **`mem.vars_max() = 20`** — that is the **`create`** size, not `var_slots`.

**`mem.vars_used()`** / **`vars_avail()`** on the active context: `used` = names bound **in that storage**; `avail = capacity − used`.

### Can capacity become 21?

- **Fixed contexts:** Global stays **`var_slots`**. **`create(N)`** keeps **N**; a new bind when **`used == capacity`** → PANIC (unless the name already exists).
- **Auto contexts:** **`createAuto`** may raise **`varsMax`** until **`FLAT_MAX_VARS`**; then **`vcx.auto.limit`** (or copy failures) on further growth.
- **After recompile:** adding an 11th distinct bind name in source sets **`var_slots = 11`** in a **new** `.fb`; global **`varsMax`** on the next run is **11**. Contexts already created with **`create(20)`** still cap at **20** unless you **`create(21)`** (new ID) and copy.

Compile-time **names** are program-wide: the slot table is the universe of names the program may bind.

### VCX capacity vs value payload (pools)

Two different budgets apply on every run:

| Layer | What it limits | Typical APIs |
|-------|----------------|--------------|
| **VCX slot table** | **Distinct variable names** in one context (each name → one `FlatValue` header) | `mem.vars_max()` / `vcx.varsMax(ctx)` — per context, up to **`FLAT_MAX_VARS` (32768)** for `createAuto` |
| **VM pools** (shared across **all** contexts) | **Heavy values**: STRING REF bytes, LIST/OBJECT bodies | `mem.strref_*`, `mem.list_*`, `mem.object_*` — see [mem.md](./mem.md) and [LANGUAGE_TYPES.md](../LANGUAGE_TYPES.md) §5 |

A variable slot is small (name + tag/id). Long text, big lists, and objects live in the **string** and **collection** pools (**~64 MiB** owned string bytes cap, **256** live lists/objects, **1024** REF slots, etc.). Binding another name in a VCX does **not** grant a separate pool budget; every context uses the **same** pools.

**Implications:**

- **`createAuto`** can grow **name capacity** on one context without fixing how much **data** those names hold — payload still hits pool limits.
- **`varsCopy` / `varsCopyByNames` / `V.var`** deep-copy values → can increase **pool** use (duplicate LIST/OBJECT/REF), not just `vars_used`.
- Worst-case **slot table** memory for one context at max capacity is on the order of **single-digit MiB** (empty slots); worst-case **payload** is governed by pool constants, not by `vars_max`.

## Typed dynamic binds (`dSchema*`)

For **`name:/typeExpr`** where the STRING may name a **`<schema>`** (T4), each VCX context has a policy:

| Native | Role |
|--------|------|
| **`V.dSchemaAllow(ctx, allow)`** | **`allow`** must be NUMBER exactly **`0`** or **`1`**. **`0`** denies every dynamic STRING bind to a **`<schema>`**. **`1`** permits schemas subject to the optional whitelist. Atomics (`u8`, `t4`, `o`, …) are not controlled by this switch. New contexts, including global context **1**, default to **allow = 1** with no whitelist active. |
| **`V.dSchemaList(ctx, list)`** | Replaces the context's schema whitelist. `list` must be a LIST with at most **32** STRING entries. Each entry must be a nonempty schema token in angle brackets, such as **`"<stock>"`**, with a schema name of at most **63 bytes**; surrounding whitespace is accepted. The list setter validates token syntax, not whether the schema is declared; an undeclared schema is rejected later when a dynamic bind tries to resolve it. **`[]`** activates an empty whitelist and therefore denies all dynamic schema binds (fail-closed). If `allow = 0`, the allow switch still denies every schema regardless of the list. |

A failed **`dSchemaList`** update is atomic: an invalid entry or an oversized list does not partially replace the previous whitelist. Duplicate entries are harmless. Errors are **`vcx.dSchemaList.arg`** (not a LIST / unreadable list), **`.invalid`** (unknown context), **`.limit`** (more than 32 entries), and **`.entry`** (entry is not a valid `<schema>` token). **`dSchemaAllow`** uses **`vcx.dSchemaAllow.arg`** for invalid arguments and **`.invalid`** for an unknown context.

The policy belongs to each VCX context; changing context with **`V.set()`** changes which policy applies to subsequent dynamic binds. Context **1** is the initial global context; use **`V.current()`** or literal **`1`** as **`ctx`**.

## `mem.*` vs `vcx.*`

**`mem.vars_used`**, **`mem.vars_max`**, **`mem.vars_avail`**, **`mem.free`**, and other **`mem.*`** counters refer to the **active** context (same as **`vcx.current()`**). Use **`vcx.varsUsed(ctx)`**, **`vcx.varsMax(ctx)`**, … to inspect another context without **`set`**.

With **VCX off**, **`mem.vars_max()`** is always program **`var_slots`** (single storage).

## Control flow

**`vcx.set`** is **not** restored on **`return`** from a `#sub`. Save **`V.current()`**, restore explicitly after **`call`** if needed.

## `io.ctx*` (capture) and **`V.set`**

**`io.ctxout`**, **`io.ctxerr`**, and **`io.ctxin`** bind to a variable **by name** and **`STR_REF` id** (see [IO_CONTEXTS.md](../IO_CONTEXTS.md) § `io.ctx_stale`). When you **`V.set(otherCtx)`**, the **active** storage changes: a name such as **`buf`** may refer to **nothing** or a **different** ref in that context.

- **Safe:** capture to **`buf`** in global, **`V.set(scratch)`**, then **`V.set(1)`** back — global **`buf`** still holds the same ref; output continues to append to that buffer.
- **Unsafe without fixing the binding:** capture in global, switch to scratch, then **`io.out`** / **`io.err`** while **`buf`** is not the same ref in scratch — **PANIC** **`io.ctx_stale`**.

Restore **`tout`** / **`terr`** when you need terminal output again; captured text is in the REF until you print it (e.g. `io.outln(buf)`).

## PANIC sub-reasons (summary)

| Situation | Typical reason string |
|-----------|------------------------|
| Bad context ID on **`set`** | **`vcx.set.invalid`** |
| Bad **`ctx`** on **`isactive`** | **`vcx.isactive.ctx`** |
| Bad args / alloc for **`create`** | **`vcx.create.arg`**, **`vcx.create.limit`**, **`vcx.create`** |
| Bad args / limit for **`createAuto`** | **`vcx.createAuto.arg`**, **`vcx.createAuto.limit`**, **`vcx.createAuto`**, **`vcx.auto.limit`**, **`vcx.auto.alloc`** |
| Missing var on **`var`** | **`vcx.var.missing`** |
| Deep copy failure on **`var`** | **`vcx.var.copy`** |
| Bad **`ctx`** on **`hasVar` / `varsUsed` / …** | **`vcx.<fn>.ctx`** (e.g. **`vcx.varsMax.ctx`**) |
| Bad / missing arg on **`vars*`** stats | **`vcx.<fn>.arg`** |
| Copy capacity / failure | **`vcx.varsCopy.capacity`**, **`vcx.varsCopy.copy`** (and same for **`varsCopyLike`**) |
| Empty or bad glob pattern | **`vcx.varsCopyLike.pattern`** |
| **`destroy`** on global / active / unknown | **`vcx.destroy.global`**, **`vcx.destroy.isactive`**, **`vcx.destroy.notfound`** |
| **`varsCopyByNames`** bad lists / length / names | **`vcx.varsCopyByNames.list`**, **`.length`**, **`.name`** |
| **`varsCopyByNames`** missing source / capacity / copy | **`vcx.varsCopyByNames.missing`**, **`.capacity`**, **`.copy`** |
| **`dSchemaAllow`** invalid allow value / unknown context | **`vcx.dSchemaAllow.arg`**, **`vcx.dSchemaAllow.invalid`** |
| **`dSchemaList`** invalid list / unknown context / over limit / bad entry | **`vcx.dSchemaList.arg`**, **`.invalid`**, **`.limit`**, **`.entry`** |

Line modifiers **`?`** / **`~`** follow the usual native rules ([SPECIFICATION.md](../SPECIFICATION.md) §1.2.2).
