# Optional native modules

**Core natives** (`io`, `json`, `str`, `date`, `clock`, `mem`, `file`, `panic`, `guard`) are always linked into `flvm`. Call them directly; no header declaration required. API tables: [io.md](./io.md), [json.md](./json.md), [str.md](./str.md), [date.md](./date.md), [clock.md](./clock.md), [mem.md](./mem.md), [file.md](./file.md), [panic external errors](../PANIC_EXTERNAL_ERRORS.md). Normative I/O: [IO.md](../IO.md), contexts: [IO_CONTEXTS.md](../IO_CONTEXTS.md). Optional alias: `use native mem with M` → **`mem.*` and `M.*` in that file only**.

**Optional natives** extend the VM (for example trigonometry, HTTP, DOM, CSV). Declare them in the **header** of each `.fl` file (before the first `#block`), in the same region as `use "file.fl" as #Prefix`.

`use native` is a compile-time module declaration, not a runtime `native.*`
namespace. The module name after the directive is the namespace used by calls
(e.g. `http.create`, `csv.reader`, `list.pack`). Core modules remain callable
without a declaration; optional modules must be declared in each source file
that uses them.

## Syntax

```text
use native math.trig with trig
use native math.trig
use native mem with M
```

| Form | In that `.fl` file |
|------|---------------------|
| `use native math.trig` | Only **`math.trig.*`** |
| `use native math.trig with trig` | Only **`trig.*`** (not `math.trig.*`) |
| `use native mem with M` | **`mem.*` and `M.*`** (core keeps canonical) |

## Scope (per file)

- **`use native … with …` applies only in the source file** where it appears. Blocks defined in that file use its declarations; other linked files do **not** see your alias.
- Two libraries may both use **`with m`** for **different** modules — no conflict (`lib/a.fl`: `list with m`, `lib/b.fl`: `obj with m`).
- **FNAT** in `.fb` is still the union of optional modules used anywhere (for plugin load). Aliases are resolved at compile time per file.

## Shared alias in one file

You may attach several optional modules to the **same** alias in **one** file:

```text
use native list with kit
use native obj with kit
```

Then use **`kit.push`**, **`kit.get`**, etc. If two modules expose the same function name under **`kit`** (e.g. **`kit.len`** from `list` and `obj`), compilation fails: **`kit.len already exists (list, obj)`**.

## Reserved alias names

The token after **`with`** must **not** equal any **module id**: `io`, `str`, `json`, `date`, `clock`, `http`, `uiweb`, `dom`, `env`, `path`, `fs`, `enc`, `re`, `hash`, `dbsl`, `dblm`, `mem`, `file`, `math`, `math.trig`, `math.stats`, `math.mdim`, `math_gpu`, `list`, `obj`, `vcx`, `executor`, `csv`, `task`, `channel`, `sync`, `mq`, `ffi`, `proc`. Example: `use native list with math` → error.

## Core vs optional

- **`use native io`** (or `json` / `str` / `date` / `clock` / `mem` / `file` without `with`) is an error — use **`use native mem with Alias`** only when you want a short prefix; canonical names always work.
- Duplicate **`use native`** for the **same module** in one file is an error.

## `io.docs`

Uses the **`use native` table of the file where the call appears** (not program-wide). **`io.docs('mem')`**, **`io.docs('list')`**, or a **local alias** (`io.docs('trig')`) when declared in that file. Same-file union for shared **`kit`**. Alias unknown in that file → **`unknown module`**. See [IO.md §2.1](../IO.md#21-introspection-iodocs).

## Core modules (documented)

| Module | Doc |
|--------|-----|
| `io` | [io.md](./io.md) — behavior [IO.md](../IO.md) |
| `io.ctx*` | [IO_CONTEXTS.md](../IO_CONTEXTS.md) |
| `json` | [json.md](./json.md) — [IO_COLLECTIONS.md](../IO_COLLECTIONS.md) |
| `file` | [file.md](./file.md) |
| `str` | [str.md](./str.md) |
| `date` | [date.md](./date.md) |
| `clock` | [clock.md](./clock.md) — monotonic elapsed-time measurements |
| `mem` | [mem.md](./mem.md) |
| `panic` | [PANIC_EXTERNAL_ERRORS.md](../PANIC_EXTERNAL_ERRORS.md) — task-local external error diagnostics |
| `guard` | [guard.md](./guard.md) — evaluate guard comparison text to BOOL (`truly` / `falsely`) |

## Optional modules (documented)

| Module | Doc |
|--------|-----|
| `ffi` | [ffi.md](./ffi.md) — native shared libraries, explicit C ABI calls, asynchronous `void` callbacks, handles, and ELF symbol discovery |
| `proc` | [proc.md](./proc.md) — native process configuration and process IDs (Linux/Android only; execution APIs are added in later stages) |
| `uibash` | [uibash.md](./uibash.md) — interactive terminal sessions, keyboard events, cursor control, and redraw (native POSIX terminal only; docs also appear in FLEditor) |
| `http` | [http.md](./http.md) — synchronous HTTP/HTTPS requests |
| `sockets` | [sockets.md](./sockets.md) — WebSocket client/server peer APIs, listener-wide graceful shutdown, lifecycle states, native listener, multi-client event handlers and platform behavior |
| `dom` | [dom.md](./dom.md) — HTML5 parsing, DOM, CSS selectors |
| `env` | [env.md](./env.md) — process / override env + program argv |
| `path` | [path.md](./path.md) — string path join / base / dir / ext / normalize |
| `fs` | [fs.md](./fs.md) — exists / mkdir / listDir / remove / isFile / isDir |
| `enc` | [enc.md](./enc.md) — encode/decode hex, base64, url*, bin/oct/b32 |
| `re` | [re.md](./re.md) — PCRE2 test/match/find/replace/split |
| `hash` | [hash.md](./hash.md) — digest (md5/sha*) + randomBytes |
| `math` | [math.md](./math.md) |
| `math.trig` | [math.trig.md](./math.trig.md) |
| `math.stats` | [math.stats.md](./math.stats.md) |
| `math.mdim` | [math_mdim.md](./math_mdim.md) |
| `math_gpu` | [math_gpu.md](./math_gpu.md) — GPU `calc` / `calc_list` (Vulkan; `make math_gpu=1`) |
| `list` | [list.md](./list.md) |
| `obj` | [obj.md](./obj.md) |
| `vcx` | [vcx.md](./vcx.md) |
| `executor` | [executor.md](./executor.md) |
| `csv` | [csv.md](./csv.md) |
| `bytes` | [bytes.md](./bytes.md) — binary buffer read/write/slice |
| `dbsl` | [dbsl.md](./dbsl.md) — SQLite connections, SQL execution, prepared statements and row access |
| `dbmar` | [dbmar.md](./dbmar.md) — MariaDB/MySQL over DSN; Native only (see matrix) |
| `dblm` | [dblm.md](./dblm.md) — LMDB ordered key/value environments |
| `task` | [task.md](./task.md) — cooperative task spawn/wait/sleep/state and event handlers |
| `channel` | [channel.md](./channel.md) — runtime-owned shared data and transactions |
| `mq` | [mq.md](./mq.md) — bounded runtime-owned message queues, delivery settlement, retry and dead-letter queues |
| `uiweb` | [uiweb.md](./uiweb.md) — FLEditor popup windows, per-window HTML/JavaScript and event bridge (WASM currently) |
| `sync` | [sync.md](./sync.md) — scheduler-aware Mutex (`mx`), Named Locks (`nl`) and Resource Locks (`rl`) |

## WASM availability

**Default FlEditor build** (`make fleditor-wasm` / `make rebuild` with `emcc`): same optional flags as native (`http=0`, `fs=0`, …). Inspect the linked set with **`flat_wasm_mods()`** (playground) or compare to **`bin/flvm --mods`**. The `sockets` native module is available in WASM through the browser JavaScript WebSocket backend (`FLAT_WASM_BROWSER_WEBSOCKET=1`). It does not link libcurl or require pthreads; connection establishment is asynchronous and browser CSP/mixed-content policies still apply.

| Status | Meaning |
|--------|---------|
| **✅** | Same API surface; differences are host wiring only (if any) |
| **partial** | API present, but host semantics differ (sandbox, CORS, Settings map, …) |
| **❌** | Not linked / not offered on that host |

| Module | Native (`flvm`) | WASM (FlEditor) | Note |
|--------|-----------------|-----------------|------|
| `io` | ✅ | partial | stdout/stderr → xterm pane; redirects/`ctx*` OK — [io.md](./io.md), [IO_CONTEXTS.md](../IO_CONTEXTS.md) |
| `json` | ✅ | ✅ | |
| `str` | ✅ | ✅ | |
| `date` | ✅ | ✅ | |
| `clock` | ✅ | ✅ | |
| `mem` | ✅ | ✅ | |
| `file` | ✅ | partial | FlEditor: project **MEMFS** (`/fleditor`), not host disk — [file.md](./file.md) |
| `http` | ✅ | partial | native **libcurl**; WASM **Fetch + Asyncify** + **CORS** — [http.md](./http.md) |
| `sockets` | ✅* | partial | WebSocket client on native/browser backends; native-only server listener and event bridge — [sockets.md](./sockets.md) |
| `dom` | ✅ | ✅ | WASM requires **bundled** Lexbor (`dom_compile=1`) — [dom.md](./dom.md) |
| `env` | ✅ | partial | WASM: **Settings → Env** / Program args only (no OS `getenv`) — [env.md](./env.md) |
| `path` | ✅ | ✅ | pure strings; sep via `file.sep` / Settings → Path — [path.md](./path.md) |
| `fs` | ✅ | partial | native OS FS; WASM **MEMFS** sandbox — [fs.md](./fs.md) |
| `enc` | ✅ | ✅ | [enc.md](./enc.md) |
| `re` | ✅ | ✅ | WASM: bundled PCRE2 (`re_compile=1`) — [re.md](./re.md) |
| `hash` | ✅ | ✅ | same C in `external/hash/` — [hash.md](./hash.md) |
| `bytes` | ✅ | ✅ | [bytes.md](./bytes.md) |
| `dbsl` | ✅ | partial | SQLite bundled in WASM; FLEditor persists explicitly tagged project databases through IndexedDB at runtime boundaries — [dbsl.md](./dbsl.md) |
| `dbmar` | ✅ | ❌ | Native MariaDB Connector/C; optional `make flvm dbmar=1` — [dbmar.md](./dbmar.md) |
| `ffi` | optional (`make ffi=1`) | ❌ | Requires libffi development files; native shared-library loading and asynchronous `void` callbacks — [ffi.md](./ffi.md) |
| `proc` | partial (Linux/Android) | ❌ | Process configuration only in this stage; Windows and WASM are not supported — [proc.md](./proc.md) |
| `uibash` | partial (native POSIX terminal) | ❌ | Interactive terminal API; FLEditor Docs includes the reference page, but browser WASM does not link the runtime module — [uibash.md](./uibash.md) |
| `dblm` | ✅ | build integrated; browser persistence/export pending | same LMDB engine compiled in WASM; environment directories are not yet integrated with FLEditor IndexedDB — [dblm.md](./dblm.md) |
| `math` / `math.trig` / `math.stats` / `math.mdim` | ✅ | ✅ | Linux plugins `.so`; embedded in WASM — [math.md](./math.md) |
| `math_gpu` | optional (`make math_gpu=1`) | ❌ | Native Vulkan compute only — [math_gpu.md](./math_gpu.md) |
| `list` / `obj` | ✅ | ✅ | |
| `vcx` / `executor` | ✅ | ✅ | |
| `csv` | ✅ | ✅ | |
| `sync` | ✅ | ✅ | runtime-owned Mutex, Named Locks and Resource Locks; cooperative scheduler in WASM — [sync.md](./sync.md) |
| `mq` | ✅ | partial | runtime-owned bounded queues, ACK/NACK, NO_REPLY recovery and bounded retry policy — [mq.md](./mq.md) |
| `uiweb` | ❌ | partial | FLEditor popup host and WASM native API; native desktop WebView backend is not implemented yet — [uiweb.md](./uiweb.md) |

**Not shipped yet** (out of this matrix): `net` / `ws`, future `uiwin` / `uibash` modules, pthread task workers — see [native-modules-roadmap](../../.cursor/plans/native-modules-roadmap.plan.md).

Build toggles and `mods=` test skips: [TOOLCHAIN.md](../TOOLCHAIN.md#optional-modules-http0).

## Native handlers: parsing call arguments

When a native splits `inner` into several RHS expressions and parses them **one after another**, ephemeral **LIST** / **OBJECT** literals from the first parse can lose their slot before the next parse runs. Handlers live in `src/lib/mod_*.c`; shared helpers are in [`flat_native_util.h`](../../include/flat_native_util.h) and [`native_parse_rhs.c`](../../src/lib/native_parse_rhs.c).

| Helper | Use when |
|--------|----------|
| `flat_native_parse_expr` | Single operand, last operand, or only scalars (STRING/NUMBER/BOOL). |
| `flat_native_parse_rhs` | Operand parsed **before** another `parse_*` in the same call. |
| `flat_native_parse_rhs_release` | On every exit path after a pinned operand (including errors). |

Rule of thumb: if a later argument can be a literal `[…]` or `{…}` and you still need the earlier collection id, **pin** the earlier operands with `parse_rhs` until the handler finishes. Variadic builders (e.g. `list.pack`) pin each element in the loop. Tests: `test/cases/vm_fixes/006_*`, `007_*`, `math_mdim/007_*`.

User **`def` calls** with multiple inline literals are lowered to sequential `__fl_tmp_i = …` assignments (retain per slot). **`flc`** must split call arguments with bracket-aware commas (`()`, `[]`, `{}`) in `flat_func_split_param_list` / `split_call_param_list` (`flat_func.c`, `flat_func_tag.c`) — otherwise `[1, 2], [3, 4]` is parsed as too many args. Regression: `test/cases/func/032_*` … `035_*`.

