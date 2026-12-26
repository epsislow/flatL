# UIB1-v1 — Core Boundary and Integration Audit

**Status:** architecture/audit checkpoint; no UIBASH runtime implementation in this iteration.  
**Baseline:** `flatL-main-UIBASH-roadmap.zip` (2026-12-26).  
**Scope:** establish the smallest safe boundary for UIBASH Core and reserve the two test suites.

## 1. Findings from the current source tree

### Native module integration

The existing native-module build is already designed for optional modules. `Makefile` controls module feature macros and source lists; `src/lib/native_mods.c` reports which modules are built; `src/lib/native_registry.c` contains native metadata/dispatch registration. UIBASH should follow this path and must not be added to the unconditional module list.

The native terminal backend is platform-specific. It must not be compiled into the WASM build, and the Core must not depend on POSIX terminal APIs.

### Tasks and UDE

The task module already exposes the relevant UDE primitives:

- `task.createTopic()`
- `task.createEvent(topicId, eventName)`
- `task.spawnFor(sourceId, sourceKind, eventName, #handler, options?, ...)`
- `task.emit(topicId, eventName, value)`
- `task.closeEvent(topicId, eventName)`
- `task.closeTopic(topicId)`
- `task.stopFor(subscriptionId)` / `task.cancelFor(subscriptionId)`

These are existing public primitives, not a reason to create a second event dispatcher. UIBASH should own its topic/subscription IDs internally. Exact subscription options and shutdown ownership must be checked at the point where the Core starts using them.

### Existing I/O is not an interactive terminal API

`io` is currently line/character-oriented. The shared `FlatIoService`/`FlatIoReactor` is a generic descriptor readiness service, not a terminal UI loop. UIBASH should not silently repurpose the blocking `io.in*` contract as a raw-key API.

### FLEditor terminal host

FLEditor already creates an xterm.js `Terminal` in `docs/fleditor_site/js/fleditor.js`. It forwards terminal output through `flatWasmOnStdout`/`flatWasmOnStderr` and currently routes `term.onData(...)` into the existing line/character input path (`handleTerminalIoData`). This is a useful host integration point, but it is currently designed for `io.in*`, not for a general key-event stream.

`src/fleditor_wasm/flat_wasm_io.c` provides the current WASM stdout/stderr and line/character input bridge. UIBASH WASM integration should be added as a distinct input/output contract; it must not change existing `io.in*` behavior.

## 2. UIBASH Core boundary

Core owns session state and orchestration only. It must not directly read a file descriptor, switch terminal modes, call browser APIs, or render glyphs.

The initial conceptual backend boundary is:

- start/attach a host session;
- receive normalized input bytes or key records;
- receive terminal-size changes;
- submit a batch of terminal output;
- stop/detach the host session and restore/release host resources.

The exact C interface and public FlatL API are intentionally not frozen in UIB1-v1. They will be derived from the native and WASM host constraints before runtime code is added.

Core must reuse the existing task scheduler and UDE. It must not create a private scheduler, per-key task fan-out, or an independent event queue system.

## 3. Test suite layout

All UIBASH tests are grouped under the two named suites:

- `test/cases/uibash/` — shared Core semantics and native-terminal behavior. Host-specific native tests may use PTYs and platform guards, but must remain discoverable under this suite.
- `test/cases/uibash_wasm/` — WASM runtime and FLEditor/xterm.js host integration. Browser/Node host smoke helpers may live under `test/fleditor/uibash_wasm/`, invoked by cases in this suite.

Do not put UIBASH cases in the generic `io`, `task`, or `fleditor` suites. Existing generic regressions remain where they are; UIBASH-specific coverage belongs in these two suites.

The directories are reserved in this audit checkpoint. Executable cases will be added together with the first behavior they validate; empty placeholder tests are deliberately avoided.

## 4. Explicit non-goals for UIB1-v1

- No public `uibash.*` native functions yet.
- No terminal raw-mode implementation or POSIX polling loop.
- No xterm.js event bridge changes.
- No widget registry or widget implementation.
- No changes to existing `io.in*` behavior.
- No new scheduler, task type, UDE mechanism, or shutdown coordinator.

## 5. Next small implementation slice

UIB1-v2 should add only the optional-module/build skeleton and a minimal Core/session object with deterministic create/destroy behavior, plus focused tests in `uibash`. It should still avoid terminal acquisition, key decoding, redraw scheduling, and widgets. Those belong in later increments after the ownership contract is validated.
