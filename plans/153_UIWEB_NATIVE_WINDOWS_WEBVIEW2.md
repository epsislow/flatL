# 153 — UIWeb Native Windows Backend (WebView2)

## Status

Architecture and dependency boundary established from Archive 686. The Windows
adapter, event ingress, and opt-in build wiring have since been implemented.
A real Windows/WebView2 compile, launch, and end-to-end UI event test are still
required before the native Windows backend can be considered operational.
FLEditor/WASM remains the fully validated backend.

## Goals

- Keep the existing FlatL `uiweb.*` API unchanged.
- Keep native UIWeb optional: ordinary `flvm` builds must not acquire WebView2,
  C++ or GUI-library dependencies.
- Implement the first native backend for Windows/MSYS2 UCRT64 using the
  `webview/webview` C/C++ abstraction, backed by Microsoft Edge WebView2.
- Keep all WebView objects on their owning GUI thread. FlatL worker tasks submit
  commands; they never call WebView APIs directly.
- Preserve multiple independent `windowId` values, page contexts and event
  channels.

## Dependency decision

Use upstream `webview/webview` rather than binding FlatL directly to WebView2
COM interfaces. The upstream project supports Windows/WebView2 and documents a
C++14 requirement for Windows, including current MinGW-w64/MSYS2 compatibility.
It provides `webview::webview`, a blocking `run()` event loop, and a
thread-safe `dispatch()` mechanism for scheduling work on the owning GUI thread.

The WebView2 Runtime is a runtime prerequisite on supported Windows versions.
The upstream library can use its built-in loader implementation; shipping
`WebView2Loader.dll` is not mandatory when that implementation is enabled.

Reference: https://github.com/webview/webview (README, Platform Support,
Windows prerequisites, Getting Started, and Thread Safety sections).

## Threading model

The FlatL UI Task remains a logical scheduler role, not an OS thread. The native
backend owns the platform UI execution context. For the initial Windows design,
each native WebView instance is created, run, dispatched to, and destroyed on
its own dedicated STA/UI thread. This avoids trying to run multiple blocking
`webview::run()` loops sequentially on one thread. Cross-thread FlatL commands
are copied and submitted with the WebView dispatch mechanism. The backend must
not retain pointers into FlatL VM values or temporary strings.

The backend manager owns all per-window records and joins every window thread
before reporting the UI runtime fully stopped. Stop is idempotent and wakes the
FlatL UI Task waiting in `uiweb.wait(ui)` only after native windows have
terminated and resources have been released.

## API mapping

| FlatL API | Native backend operation |
|---|---|
| `uiweb.create()` | Reserve a logical window record and stable ID |
| `uiweb.start()` | Start the backend service and launch pending WebView windows |
| `uiweb.html(id, html)` | Copy HTML and dispatch `set_html` to that window |
| `uiweb.title(id, title)` | Copy title and dispatch `set_title` |
| `uiweb.evaljs(id, js)` | Copy script and dispatch `eval` |
| `uiweb.close(id)` | Dispatch termination and join/reap that window |
| `uiweb.stop(ui)` | Request termination for all owned windows |
| `uiweb.wait(ui)` | Cooperatively wait until manager state becomes stopped |
| `uiweb.state(ui)` | Read manager lifecycle state |

## JavaScript event bridge

The native backend will expose the same `flat_emit(name, payload)` page API as
FLEditor. The WebView binding callback must only validate/copy bounded data and
hand it to the FlatRuntime event ingress. It must not execute VM code or create
FlatValue instances on the WebView callback thread. The runtime scheduler will
publish events through the existing `uiweb` source and `task.spawnFor()` path.

The event queue limits and JSON validation must be shared with, or equivalent
to, the current WASM ingress. No MQ intermediary or second subscription system
will be added.

## Build contract

- Default: `UIWEB=0`; no C++ compiler, WebView headers, WebView2 SDK or GUI
  libraries are required.
- Opt-in: `UIWEB=1`; supported only on Windows for this first backend. Requires
  a C++14-capable compiler and the configured upstream webview dependency.
- WASM: remains independent and must never include the native WebView headers,
  C++ sources or Windows libraries.
- Linux/WebKitGTK and macOS/WKWebView remain later backends behind the same
  internal backend contract.

The exact Makefile wiring and native C++ adapter are deliberately not marked
complete in this foundation stage; they will be added together with a real
backend implementation so `UIWEB=1` never links a nonfunctional placeholder.

## Validation plan

Before declaring Windows backend complete:

1. Compile with MSYS2 UCRT64 and `UIWEB=1`.
2. Verify standard `make` with `UIWEB=0` has no WebView/C++ link dependency.
3. Create two native windows and verify independent HTML, title and JavaScript.
4. Verify `flat_emit()` from both windows reaches `task.spawnFor()` with the
   correct source `windowId`.
5. Verify worker-originated `html`, `title`, `evaljs` and `close` are dispatched
   to the owning UI thread.
6. Verify `stop`/`wait` join all window threads and leave no runtime-owned
   threads or WebView instances.
7. Verify missing WebView2 Runtime produces a useful deterministic diagnostic.

User-side Windows testing is expected after a build is available; it is not a
blocker for designing and implementing the backend in earlier stages.

## Archive 687 progress — native backend ABI boundary

Added `include/flat_uiweb_native.h` as the C ABI between the FlatRuntime and a
platform implementation. It covers configuration/event callback registration,
window creation, start, HTML/title/JavaScript updates, close, stop/wait/state,
and shutdown. Added a default disabled implementation in
`src/platform/flat_uiweb_native_stub.c`; it is deliberately inert and reports
an explicit unavailable status. The native runtime callback path now delegates
to this ABI instead of hard-coding WASM-only failure branches. The default
build therefore remains dependency-free and preserves the existing WASM path.

A focused FLVM test (case 171) verifies every disabled-stub operation fails
cleanly and deterministically. This stage does not yet include WebView2 or a
Windows C++ adapter; those are the next implementation step.

## Archive 688 progress — per-window native adapter

Added the first Windows adapter implementation in
`src/platform/flat_uiweb_native_windows.cpp`. It uses the upstream C++ WebView
API and creates each WebView on its own owning thread, with `run()` maintaining
the GUI message loop and `dispatch()` marshalling HTML/title/JavaScript updates.
The adapter supports pre-start window registration, initial HTML/title,
additional windows created after start, individual close, global stop/wait,
state reporting, and per-window close notifications through the configured
backend callback.

Added `test-uiweb-native-manager-mock`, which compiles the adapter against a
small deterministic mock of the upstream WebView surface and exercises two
initial windows, dynamic creation, dispatch, individual close, global stop,
wait/join, state transitions and close notifications. This validates the
manager's threading/lifecycle contract, not the actual WebView2 SDK or native
window rendering.

The adapter source is not yet linked into `flvm`; build-flag/link integration
and native FlatRuntime event-queue wiring are the next step. A Windows/MSYS2
build with the real upstream dependency is still required before claiming a
working native WebView2 backend.

## Windows adapter compile check

The adapter source is intentionally not linked into `flvm` yet. On an MSYS2
UCRT64 shell, place upstream `webview/webview` tag `0.12.0` under
`external/webview` and extract the Microsoft WebView2 SDK NuGet package so
`WebView2.h` is available under `external/webview2/build/native/include`.
Then run:

```sh
make uiweb-native-windows-compile
```

Override `WEBVIEW_ROOT` and `WEBVIEW2_INCLUDE` when using different locations.
This target checks the real Windows headers and compiles the adapter object;
it does not link the adapter or claim a runtime/GUI test.

## Archive 690 progress — native event ingress to scheduler

The FlatRuntime now configures `FlatUiWebNativeConfig` when the optional native
backend reports itself available. Its callback only copies the event name and
JSON payload into the runtime-owned bounded queue; it does not parse values or
run FlatL code on the WebView thread. The queue is shared by native and WASM
hosts and retains the established limits: 256 events, 1 MiB queued payload
bytes, and 64 KiB per payload.

`runtime_schedule_internal()` drains one queued UIWeb event before normal
external event-handler dispatch. JSON parsing, envelope construction
(`{windowId, payload}`), and `flat_runtime_event_publish()` therefore execute
on a scheduler thread and use the same `task.spawnFor()` path for native and
WASM. When the final native window closes, its `close` event causes the
scheduler to wake a UI Task suspended in `uiweb.wait(ui)`. Runtime destruction
joins the native backend and frees any queued events before releasing runtime
resources.

Validation in this archive: `make test-uiweb-native-manager-mock` passes;
`make TEST_BIN=bin/uiweb-runtime-run-test test-runtime-run-integration` builds
and `./bin/uiweb-runtime-run-test test/cases/flvm/001_min_ok/min_ok.fb` reports
`runtime-run-integration-ok`. These checks validate the native adapter callback
contract and compile/run the default-stub runtime path. They do not yet
validate an actual Windows/WebView2 runtime or a full native event-handler
round-trip. The default `flvm` target still uses the disabled stub; optional
Windows build/link integration remains outstanding.


## Archive 691 progress — opt-in Windows build wiring

The Makefile now exposes `UIWEB=0` (default) and `UIWEB=1` (Windows/MSYS2
only). The default source list retains the disabled C stub and does not invoke
C++; the opt-in source list excludes the stub, compiles the C++ adapter against
`webview/webview` 0.12.0 and the WebView2 SDK headers, and links the C++ runtime
and documented Windows system libraries. The adapter object is included in
`flvm`, `flatl`, and the shared FLVM integration-test object set.

`make UIWEB=1 flvm` is the intended opt-in command. `WEBVIEW_ROOT` and
`WEBVIEW2_INCLUDE` remain overrideable. This environment is Linux, so the real
Windows compile/link was not run; the default build and mock adapter tests are
validated separately. The actual WebView2 Runtime launch and UI event round-trip
remain pending Windows verification.
