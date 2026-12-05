# Native module `executor`

**Fast `def` executors** for **`func:executor`** blocks — replaces the FlatL/`vcx` sequence in `blocks/executor.fl` with four natives. **Optional** core plugin (like `vcx`):

```text
use native executor with E
use "blocks/native-exec.fl" as #ne_
func:executor #ne_executor.unique.scope
```

`blocks/executor.fl` (`#fl_*`) is unchanged; use **`blocks/native-exec.fl`** (`#ne_*`) when you want the native path.

## Quick example

```text
use native executor with E
use "blocks/native-exec.fl" as #ne_
use native math with m

func:executor #ne_executor.unique.scope

def add(a, b) -> sum
  m.calc('a + b') -> sum
  return

#main
  add(2, 3) -> r
  io.outln(r)
  OK
```

## Syntax

| Form | Example |
|------|---------|
| Assign label | `blockId = E.uniqueBegin()` |
| Statement | `E.uniqueEnd()` |

**`uniqueBegin` / `globalBegin`** return a **NUMBER** — the same **block id** as `targetBlock` on the instr VCX (for **`call block blockId`**, like `__run_block` / `runId` in `blocks/executor.fl`). The executor block then uses **`call block blockId`** for the function body, then **`*End()`** with no arguments.

With **`use native executor with E`**, the qualified names are **`executor.uniqueBegin()`**, …; examples use alias **`E.*`**.

## Function reference

| Call | Arguments | Returns | Panic (no modifier) |
|------|-----------|---------|---------------------|
| **`E.uniqueBegin()`** | — | NUMBER — body **block id** for **unique** scope | `executor.begin.*` (see below) |
| **`E.uniqueEnd()`** | — | — | **`executor.end.noframe`**, teardown / `vcx.*` |
| **`E.globalBegin()`** | — | NUMBER — body **block id** for **global** scope | same family as unique begin |
| **`E.globalEnd()`** | — | — | **`executor.end.noframe`**, teardown / `vcx.*` |

### Begin (shared semantics)

On **`OP_CALL_FUNCTION`**, the runtime already created an **instr VCX** (`V.callInstr()`). **Begin**:

- **Unique:** `createAuto(funcVcxSlots)`, `bindCallParams`, sets **`__calle_id`** on the child (parity with `executor.fl`), activates child, returns **`targetBlock`** as NUMBER.
- **Global:** `bindCallParams` on **calleVcx**, returns **`targetBlock`** (caller context stays active, same as `blocks/executor.fl`).

Typical begin failures include `executor.begin.nobind`, `executor.begin.callInstr`, `executor.begin.calleVcx`, `executor.begin.target`, and `executor.begin.frame`. A unique begin can also fail while allocating the auto-growing callee context (`vcx.createAuto.*`) or binding typed parameters (`vcx.bindCallParams.*`). The native wrapper reports `executor.context` if the executor bridge is not installed.

### End (happy path)

- **Unique:** switch back to `calleVcx`, copy the declared return value(s) from the unique callee context into the caller destinations, then destroy the unique callee context and instruction VCX.
- **Global:** switch to `calleVcx` and destroy the instruction VCX. The global callee already used the shared caller/callee context, so there is no separate unique child context to destroy and no unique-scope return-copy step.

Calling **`*End()`** without a matching **`*Begin()`** on the same call, or using the wrong end operation for the top frame, → PANIC **`executor.end.noframe`** (not a silent no-op). Begin/end frames are strictly LIFO; a nested call must finish before its caller ends. The runtime supports at most **32 simultaneously open native executor frames**; exceeding the frame capacity fails the begin operation with **`executor.begin.frame`**. End operations can also fail during return copying or context teardown (`vcx.copyCallReturn.*`, `vcx.set.*`, `vcx.destroy.*`).

### Scope selection and call requirements

The four natives take **no arguments**. They are valid only while executing the executor block for an active `def` call: the VM must have installed the call-instruction VCX and the executor context. Calling them from an ordinary `#main` block, from an unrelated native callback, or through a VM path without the executor bridge is not a supported way to start a scope.

Use **unique** when each invocation needs an isolated callee VCX whose local variables are destroyed at the end. Use **global** when the callee uses the existing caller/callee VCX arrangement and should not allocate a separate unique child context. Both begin calls return the body block ID as a NUMBER; pass that ID to `call block`. The matching end call has no return value.

## PANIC unwind

If the function body PANICs before **`*End()`** (or before the FlatL executor block finishes its `V.set` / `V.destroy` teardown), the VM drains open executor state **LIFO** before jumping to `#panic.*` / `#panic.any`. This is cleanup, not a successful return: declared return values are not copied on the panic path.

- On this panic path, **`copyCallReturn` is not run** (only on happy `*End()`).
- **`#ne_executor.*`:** native **`E.*Begin/End`** frames (`flat_executor_panic_drain`).
- **`#fl_executor.*`:** pending **instr VCX** on the VM call stack (`OP_CALL_FUNCTION`) — same teardown as panic `*End`, without changing `blocks/executor.fl`.

## Benchmarks (`#ne_` vs `#fl_`)

Pair programs live under **`test/cases/bench/004`–`011`**; case **`012`** and **`sh test/bench/compare_ne_fl_executor.sh .`** print timings on stderr (`flvm --time`, default **`FLAT_NE_FL_BENCH_ROUNDS=3`**, minimum **run** ms per variant).

| Scenario (`compare_ne_fl_executor.sh`) | What it measures |
|----------------------------------------|------------------|
| **loop_unique** | **`004`/`005`**: 20 000× `inc` in a `for`, unique executor |
| **nested_triple** | **`006`/`007`**: 8 000× triple-nested `def` chain (unique) |
| **mixed_global_unique** | **`008`/`009`**: unique caller → global callee, 12 000× |
| **nested_two_inner** | **`010`/`011`**: unique `outer` with two `inner` calls, 6 000× |

All pairs use **`func:callVM 1`** so the comparison is dominated by **executor block cost** (FlatL **`V.*`** in `#fl_executor.*` vs natives **`E.*`** in `#ne_executor.*`), not call-site desugar.

**Reading stderr:** `ne_vs_fl_pct` is **`ne_ms × 100 / fl_ms`** — **ne runtime as a percentage of fl**, not “% faster”. Speedup ≈ **`fl_ms / ne_ms`**.

**Reference snapshot (informational, not a CI gate — rerun on your machine):**

Measured 2026-11-17 on a Linux dev host; `compare_ne_fl_executor.sh .`, 3 rounds, min `run_ms`.

| Scenario | `fl_ms` | `ne_ms` | ne as % of fl | ne ≈ speedup vs fl |
|----------|--------:|--------:|--------------:|-------------------:|
| loop_unique | 2218 | 581 | 26% | ~3.8× |
| nested_triple | 2647 | 601 | 23% | ~4.4× |
| mixed_global_unique | 2095 | 644 | 31% | ~3.3× |
| nested_two_inner | 1988 | 474 | 24% | ~4.2× |

Expect roughly **3–5×** lower run time for **`#ne_`** on hot **`def`** loops; absolute milliseconds vary by CPU and load. Optional gate: **`FLAT_NE_FL_REQUIRE_FASTER=1`** with **`FLAT_NE_FL_BENCH_SLACK`** (see [test/README.md](../../test/README.md)).

## Runnable example

[`examples/native_executor_nested.fl`](../../examples/native_executor_nested.fl) demonstrates two nested `def` calls using the native unique-scope executor. It uses `func:callVM 1`, imports `blocks/native-exec.fl`, and prints the value returned through both call frames. The source and helper block are also included in the FLEditor example manifest.

## Failure reference

| Operation | Panic details |
|---|---|
| Any native call without an installed executor bridge | `executor.context` |
| Begin without VM binding / active call-instruction context | `executor.begin.nobind`, `executor.begin.callInstr` |
| Missing or invalid callee context / target block | `executor.begin.calleVcx`, `executor.begin.target` |
| Unique-scope allocation or parameter binding | `vcx.createAuto.*`, `vcx.bindCallParams.*` (fallback: `executor.begin.createAuto` / `executor.begin.bindCallParams`) |
| Frame stack exhausted | `executor.begin.frame` |
| End without the matching top frame | `executor.end.noframe` |
| Return copy or context cleanup | `vcx.copyCallReturn.*`, `vcx.set.*`, `vcx.destroy.*` |

`?` / `~` can handle a native failure where the caller intentionally provides a recovery path; they do not turn an invalid begin/end sequence into a valid function call.

## Relation to `vcx`

The module calls **`flat_vcx_*` internally**; user code in executors should use **`E.*` only**, not reimplement `V.callInstr` / `varsCopyByNames` for scope setup.

Entry programs with **`def`** and default **`func:callVM 0`** still need **`use native vcx with V`** in **that entry file** — desugar injects **`V.*`** into caller blocks there (see [USER_FUNCTIONS.md](../USER_FUNCTIONS.md) § `use native vcx`, [vcx.md](./vcx.md) § User functions). With **`func:callVM 1`**, entry often omits `vcx`. The **`native-exec.fl`** unit only imports **`executor`**; it does not replace the entry declaration when strategy A applies.

## See also

- [USER_FUNCTIONS.md](../USER_FUNCTIONS.md) — `def`, `func:executor`, unique vs global
- [vcx.md](./vcx.md) — underlying context primitives
- `blocks/executor.fl` — reference FlatL implementation
- `blocks/native-exec.fl` — unique + global scopes (phase 1)