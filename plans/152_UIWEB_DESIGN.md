# 152 — UIWeb: Multi-window WebView Runtime and FlatL Event Bridge

## Status

**Architecture approved; FLEditor browser host, WASM event ingress, FlatL/WASM native API and the scheduler-level UI Task role are implemented (Archives 680–684).** The public native calls route create/start/html/evaljs/close and runtime lifecycle operations to the FLEditor host in WASM. Native desktop WebView backends remain pending; a real Emscripten build/browser end-to-end run is also pending because `emcc` is unavailable in the current validation environment.

## 1. Purpose and module family

`uiweb` is the first member of a possible `ui*` module family. It embeds an external system WebView and exposes a small bridge between the browser page and FlatL tasks. It is not a native widget toolkit and must not be named simply `ui`.

Potential future siblings such as `uiwin` (native Windows UI) or `uibash` (terminal UI) are separate ideas and are not part of this plan. The existing `dom` module is a native HTML parser; it is not the live DOM of an embedded browser.

## 2. Core design and UI Task ownership

- One `uiweb` runtime handle owns one logical UI service and any number of windows.
- Each window has its own stable numeric `windowId` and page/WebView state. All window-targeting operations require that explicit ID; there is no implicit active window.
- FlatL exposes a special UI Task execution context. The intended application structure is to spawn this task and perform UI setup/lifecycle operations there, including `uiweb.create()` and `uiweb.start()`.
- The UI Task is a FlatL-level scheduling concept; it must not be conflated with a guaranteed one-to-one operating-system thread. The backend serializes UI operations and dispatches them onto the thread/event loop required by its platform.
- FlatL worker tasks must never manipulate native WebView objects or browser-owned objects directly. Commands are handed to the UI backend and executed on its owning UI event loop.
- On platforms where a dedicated UI thread is supported, the native backend may own one (for example, a Windows WebView2 STA thread with its message pump). Where the platform requires UI work on the process main thread, the backend integrates the UI Task's commands with that main-thread event loop rather than violating the platform rule.
- In WASM, the UI Task is serviced through the existing WASM/host bridge and the browser's main-thread JavaScript event loop; it does not create a native pthread or browser DOM thread.
- The public FlatL API and lifecycle concepts remain the same across native and WASM backends. Backend-specific scheduling details remain internal.
- UIWeb is optional in native `flvm` builds, so a standard build has no WebView dependency. The FLEditor/WASM build includes the browser backend without native WebView libraries or headers.

## 3. Confirmed V1 API shape

```flat
uiweb.create() -> windowId
uiweb.html(windowId, html)
uiweb.evaljs(windowId, javascript)
uiweb.title(windowId, title)
uiweb.close(windowId)

uiweb.start() -> ui
uiweb.state(ui)
uiweb.stop(ui)
uiweb.wait(ui)
```

Semantics:

- `uiweb.create()` creates a logical window request and returns its numeric `windowId`. In Embedded mode it creates a sandboxed iframe when the UI runtime starts; in Popup mode opening is deferred until the grouped authorization click.
- `uiweb.html(windowId, html)` loads caller-provided HTML into exactly that window.
- `uiweb.evaljs(windowId, javascript)` schedules JavaScript execution in exactly that window. There is no active-window fallback.
- `uiweb.title(windowId, title)` sets the visible title for the explicit window; FLEditor uses it in embedded tab/panel labels.
- `uiweb.close(windowId)` closes only that window; it does not stop the UI runtime or affect other windows.
- `uiweb.start()` starts the single UIWeb runtime and returns a runtime handle. It is not a blocking `run forever` operation. The presentation mode is snapshotted at `start()`. In Popup mode, the initial set of windows created before `start()` is sealed as the initial authorization group; Embedded mode presents them directly.
- `uiweb.stop(ui)` explicitly requests shutdown of the whole UI runtime and its windows.
- `uiweb.wait(ui)` explicitly waits for shutdown completion.
- `uiweb.state(ui)` reports lifecycle state.
- Stopping UIWeb does not implicitly stop unrelated FlatL tasks.

The UI Task is created explicitly with `task.spawnUi(#block, ...)` and is the intended FlatL context for creating and starting the UI runtime. The scheduler records a single UI-role task per runtime; the API and ownership rules are documented in `doc_src/natives/task.md`.

After `start()`, later `create()` calls use the presentation mode selected for the active session. In Popup mode they create a new pending authorization group; additional requests while that dialog is open join the group until the user acts on it. In Embedded mode, each new window is presented immediately as a new iframe. Exact error/state names for rejected, blocked and closed windows are implementation-contract details, but operations against those states must fail deterministically rather than hang.

## 4. Page ownership: HTML, CSS and JavaScript

The application owns the complete page. UIWeb must not impose a layout system, widget model, CSS framework or DOM abstraction.

- Users provide arbitrary HTML, including `<style>` blocks.
- Users control CSS, layout, responsive behavior, animations and visual design.
- Users may include external stylesheets, scripts, images, fonts and other normal WebView-supported resources, subject to backend/runtime security policy.
- Users write their own JavaScript and attach their own DOM listeners.
- UIWeb V1 does not generate JavaScript, generate controls, bind DOM nodes to FlatL, or provide HTML component helpers.
- No automatic control/event binding layer is part of V1.

## 5. Two event origins, one FlatL subscription path

Both native WebView events and application-defined JavaScript events are exposed as event-source events for the existing `task.spawnFor()` mechanism. Do not introduce a separate `event` native module or a parallel subscription API.

### 5.1 Native WebView events

The backend captures events that the WebView already exposes natively, including navigation attempts/decisions, navigation completion, page lifecycle/load notifications and navigation errors where supported.

Navigation interception belongs in the native WebView backend (for example, the equivalent of Android's `shouldOverrideUrlLoading`), not in mandatory JavaScript listeners. The backend can apply an immediate allow/block policy and publish an observation event to FlatL.

A native callback requiring an immediate allow/block result must not synchronously wait for an ordinary FlatL worker task. Worker dispatch is asynchronous; any future dynamic policy must use an explicitly designed nonblocking/safe mechanism. V1 should use backend/default policy and any synchronous policy configuration supported by the native callback.

### 5.2 Custom JavaScript events

Expose a small JavaScript function in the page:

```javascript
flat_emit("mail.selected", { id: 123 });
flat_emit("save.clicked", { documentId: 456 });
```

`flat_emit(name, payload)` emits an arbitrary application-defined event with a structured payload to FlatL. Users write their own HTML/JS and attach listeners themselves. Form submissions, button clicks, input changes and custom interactions can all use this same generic bridge when the page author chooses to emit them.

Normal browser behavior remains normal unless the page's own JavaScript intercepts it. For example, an ordinary form submit or link navigation is not automatically converted into a custom `flat_emit()` event. Native navigation callbacks remain available independently.

### 5.3 Event source and delivery

- A window is the event source identity used by `task.spawnFor()`; the source kind is `uiweb`.
- Native and JavaScript-originated events share the same subscription/delivery path.
- Each delivered event includes its originating `windowId`; an event identifier may also be included for tracing/deduplication.
- Existing `task.spawnFor()` execution modes, bounded queues and overflow semantics should be reused rather than reimplemented in UIWeb.
- The WebView callback must not execute VM code or construct VM-owned values directly. It copies event data into a bounded native handoff queue; the runtime/scheduler performs FlatL value construction and publication.
- Event payloads are copied across the native/VM boundary; no browser-owned pointers are retained by FlatL.

Example subscription shape (illustrative; verify exact `task.spawnFor()` signature against the current public API during implementation):

```flat
sub = task.spawnFor(win1, 'uiweb', 'mail.selected', #onMailSelected)
```

## 6. Multi-window use case

A mail application can create three windows under one UI runtime:

- Window 1: mail list.
- Window 2: selected mail viewer.
- Window 3: dashboard/tools/settings.

Independent FlatL tasks can subscribe to relevant events from a window and send commands to any window using its handle. For example, a mail-selection event from Window 1 can be handled by a mail task, which loads the selected message and schedules a JavaScript update in Window 2. A dashboard task can independently update Window 3.

No task receives direct access to WebView objects. All UI operations go through the UI command queue and the platform-owned UI event loop.

## 7. Lifecycle and shutdown requirements

- UIWeb owns an explicit runtime handle and explicit window handles.
- No hidden FlatL task is created to represent the UI loop.
- The logical UI Task is separate from ordinary application work. The native backend owns or integrates with the platform-required UI event loop; it is not required to map the UI Task one-to-one onto a native thread.
- `stop()` requests orderly UI shutdown; `wait()` joins/awaits completion; `state()` exposes progress.
- Closing one window must not implicitly close other windows.
- Stopping the runtime closes all remaining windows and terminates the GUI loop in a controlled manner.
- UI shutdown does not implicitly cancel or stop unrelated FlatL tasks. Their subscriptions and behavior after a source/window closes must follow explicit `task.spawnFor()` source-closure semantics, to be specified and tested.
- Startup failure, partial window creation, command-queue saturation and shutdown races require deterministic cleanup and error reporting.

## 8. FLEditor presentation settings (confirmed)

- No automatic presentation mode or automatic fallback is provided.
- `Embedded` is the default mode. It uses one sandboxed iframe per window and never calls `window.open()`.
- `Popup` opens separate browser popup windows and retains the grouped user-authorization dialog.
- Embedded desktop layout is configurable: `tabs` shows one selected iframe, while `panels` displays all windows in a responsive panel grid.
- Embedded mobile layout always uses horizontally scrollable tabs and one visible iframe.
- Switching tabs hides other iframes without destroying them, preserving their independent DOM and JavaScript state.
- `uiweb.title(windowId, title)` provides an explicit title used for tab and panel labels.
- Presentation preferences are stored in FLEditor settings and apply to the next FlatL run; a running UIWeb session keeps its selected mode.

## 9. V1 non-goals

- Automatic JavaScript generation or control binding.
- Native FlatL UI controls, widget toolkit or layout API.
- DOM node handles or live browser DOM manipulation API.
- HTML/component framework or CSS framework.
- Automatic interception/conversion of every click, form submit or input change.
- Multiple independent UI runtimes in one FlatRuntime unless a later requirement justifies them; V1 is one UI runtime with multiple windows.
- Direct WebView calls from FlatL worker threads.
- Blocking GUI callbacks while waiting for FlatL tasks.

## 10. Implementation order and dependency

**Current priority: begin UIWeb V1 now, starting with the FLEditor/WASM browser backend.** This reflects the user's latest direction and supersedes the earlier sequencing rule that UIWeb must wait for all MQ V1 work to finish. UIWeb must remain decoupled from MQ internals: event delivery uses the existing `task.spawnFor()` machinery directly. MQ can continue independently where needed.

1. Prove the browser host/page lifecycle, grouped popup authorization and per-window `MessageChannel` transport in FLEditor.
2. Add the FlatL/WASM `uiweb` API and event-source bridge in small vertical slices, with deterministic host-side tests.
3. Prove `flat_emit()` delivery through `task.spawnFor()`, then `html()`/`eval()` routing and close/stop cleanup.
4. Treat the native desktop WebView backend as a later backend after the browser contract is proven.
5. Consider DOM/control helpers only as a separate later design, after the basic WebView, multi-window lifecycle and event bridge are proven.

## 11. Initial proof of concept and validation targets

The first working proof should demonstrate, on the selected FLEditor/WASM browser backend:

1. A FlatL program creates at least two windows.
2. It loads custom HTML containing CSS in `<style>` and user-authored JavaScript.
3. `uiweb.start()` returns while FlatL execution continues.
4. A button listener calls `flat_emit()` and a `task.spawnFor()` handler receives the event with the correct `windowId` and payload.
5. A native navigation callback observes and applies an allow/block decision without waiting for a FlatL worker.
6. A FlatL task calls `uiweb.evaljs()` to update a selected window, with the operation dispatched through the platform UI event loop.
7. Closing one window leaves the other open.
8. `uiweb.stop()` followed by `uiweb.wait()` shuts down the UI runtime cleanly while unrelated FlatL tasks follow their own lifecycle.

Tests should cover bounded event handoff, queue overflow behavior, event payload ownership, window/runtime handle lifetime, startup rollback, close/stop races, worker-pool mode and cooperative WASM/native build boundaries where supported. The first native desktop backend and its dependency/build setup must be verified before promising cross-platform parity.

## 12. FLEditor/WASM browser backend

The browser backend reuses the same public `uiweb` concepts and requests separate
browser popup windows (not internal tabs or iframes). FLEditor remains a
static/serverless host page; this path must not require a local server, FLT1 relay, WebSocket connection or
`BroadcastChannel` for communication between the host and UIWeb pages.

### 11.1 Host and page topology

- FLEditor's JavaScript is the browser UI host; FlatL runs inside its existing
  WASM runtime.
- Each UIWeb window is requested as a separate top-level popup using `window.open()`; UIWeb does not substitute an internal tab or iframe.
- The host creates a dedicated `MessageChannel` for each popup and transfers
  one port to that popup page. Each window therefore has an isolated communication
  channel, and messages are routed by the associated `windowId`.
- Commands such as `uiweb.html()` and `uiweb.evaljs()` travel from FlatL WASM to
  the FLEditor host and then over that window's port. `flat_emit(name, payload)`
  travels in the opposite direction: page → host → WASM bridge → FlatL event
  source → `task.spawnFor()` handlers.
- The host is responsible for popup creation, port setup, message validation,
  routing, and cleanup when a popup closes or its runtime stops. No server or
  network transport is introduced for this local host/page bridge.

Only pages created and controlled by UIWeb can expose the `flat_emit()` bridge.
Arbitrary external websites are outside the V1 contract: browser same-origin
protections prevent FlatL from injecting the bridge into or inspecting unrelated
external pages.

### 11.2 Grouped popup authorization

FLEditor's Run action initializes WASM asynchronously, so UIWeb window requests
may arrive after the original Run click's transient browser user activation has
expired. The host must not assume it can open popups at that later point.
Instead, it collects pending logical windows and presents one grouped
authorization dialog. The user's click on **Open all windows** is the explicit
browser user gesture used to synchronously attempt all pending `window.open()`
calls.

- The dialog lists the windows that will be opened as separate popup windows;
  it must not present them as internal FLEditor tabs or embedded iframes.
- One dialog represents all windows pending at the time it is displayed; the
  user approves or rejects the group in one action, not one window at a time.
- The list is vertically scrollable with a bounded maximum height. The dialog
  displays the total number of requested windows and one action such as
  **Open all windows (N)**.
- If a caller-provided title is supported by the final API, it is shown when
  present. The proposed `uiweb.title(windowId, title)` setter is not part of the
  confirmed API yet. If no title is supplied, use deterministic generic names
  `Window1`, `Window2`, … `WindowN`, assigned in window-creation order. Duplicate
  custom titles, if supported, remain separate entries.
- `uiweb.start()` seals the initial group of windows created before runtime
  start. Windows created after start form a later pending group. If the dialog
  for that group is already visible, additional pending windows join it until
  the user approves or rejects it. A later request after that decision opens a
  new authorization dialog.
- The approval button's click handler must synchronously call `window.open()`
  for every popup in the group before awaiting any asynchronous work. Each call
  requests a popup window (for example, with the browser's popup feature hint),
  rather than an internal tab.
- Browser settings may still cause a requested popup to be displayed as a tab
  or block it entirely; web content cannot override the user's browser policy.
  The host must detect blocked opens, report each affected `windowId`, retain
  enough state for an explicit retry action, and never claim that approval
  guarantees every popup was opened as a separate window.
- One rejection rejects all windows in that pending group. A rejected or
  popup-blocked window enters a deterministic state; commands targeting it must
  fail predictably rather than hang. A retry must be initiated by a fresh user
  gesture.

The authorization dialog is FLEditor host UI, not an HTML page supplied by the
FlatL program. The program cannot bypass the user's grouped authorization.

### 11.3 Browser-specific lifecycle and security

- Each popup page is initialized with its transferred `MessagePort`; the host
  associates that port with the stable `windowId`. The implementation must
  validate the initial handshake and avoid trusting arbitrary messages from
  unrelated windows.
- Closing a popup closes its bridge endpoint and publishes the appropriate
  UIWeb window/source-closure lifecycle event. Runtime stop closes all owned popups
  where the browser permits it and releases all ports and pending requests.
- Popup creation and `MessageChannel` transfer must be proven in the actual
  FLEditor deployment mode, including its static `file://`/served-origin use
  cases where applicable. Do not assume identical origin behavior across modes.
- The bridge copies and validates message data at the JS/WASM boundary; it must
  not retain browser-owned objects or pointers in VM values.


### 11.4 Browser runtime lifecycle and lazy behavior

- A program that does not use `uiweb` must not cause FLEditor to open any popup,
  show an authorization dialog, or initialize a visible UIWeb window. Merely
  loading/initializing the WASM runtime must never pre-open browser windows.
- `uiweb.create()` creates a logical window request/handle. In the browser
  backend it does not call `window.open()` immediately, because the call may
  occur after asynchronous WASM startup and outside transient user activation.
- HTML/title/initial page setup can be associated with the logical window while
  it is pending. Actual popup creation is deferred until the user explicitly
  approves the grouped request.
- The FLEditor host uses its own approval-button click handler to synchronously
  attempt the pending `window.open()` calls. It must not defer those calls behind
  another asynchronous operation after the click. MessageChannel setup and page
  handshake then complete asynchronously.
- The browser backend uses the browser's normal main-thread JavaScript event
  loop. It does not create a pthread/native GUI thread for UIWeb. WASM-to-host
  commands and page-to-host events are asynchronous messages; the host forwards
  validated/copied data into the WASM bridge and existing FlatL event source.
- This differs from the native desktop backend, where one runtime-managed GUI
  thread owns the native WebView event loop and all WebView objects. The FlatL
  API should preserve the same logical window/event/lifecycle concepts while
  allowing these backend-specific execution mechanics.

### 11.5 Remaining browser design details

The grouped authorization behavior and batch-sealing rule are confirmed: `uiweb.start()` seals the initial group; later requests form subsequent groups, with additional requests joining an already visible pending dialog until the user acts. A title setter remains unconfirmed and must not be exposed as part of the public API without a separate decision. The dialog still uses deterministic `Window1`…`WindowN` fallback labels in creation order.

## 13. UIWeb browser/WASM proof of concept and validation targets

The FLEditor/WASM implementation should demonstrate:

1. A FlatL program requests multiple UIWeb windows without opening popups before
   the user has authorized them.
2. FLEditor displays one grouped dialog for all currently pending windows,
   with a scrollable list, total count, optional custom titles and deterministic
   `Window1`…`WindowN` fallback names.
3. A single explicit approval action attempts to open all pending popup windows; rejection
   rejects the whole group. Browser-blocked popups are reported and can be retried
   through a fresh user gesture.
4. Each opened popup receives its own `MessageChannel` port and can exchange
   messages with the WASM host without a server, WebSocket, FLT1 or
   `BroadcastChannel`.
5. A page-authored JavaScript listener calls `flat_emit()` and the event reaches
   the correct FlatL `task.spawnFor()` handler with the right `windowId` and
   payload.
6. FlatL can issue `uiweb.html()`/`uiweb.evaljs()` commands to the correct popup, and
   closing a popup or stopping UIWeb releases its bridge resources cleanly.
7. External unrelated websites are not treated as bridge-enabled UIWeb pages.

The native desktop backend and browser/WASM backend may have different platform
mechanics, but they must preserve the same FlatL-facing window, event and
lifecycle contract wherever the host platform supports it.


## 14. Browser host implementation checkpoint — Archive 680

The first host-side vertical slice is implemented without exposing a FlatL
native/API prematurely:

- `docs/fleditor_site/js/fleditor-uiweb.js` provides the FLEditor browser host
  owner. It allocates stable numeric window IDs, stores pending HTML, seals the
  initial group at `start()`, batches later requests while the authorization
  dialog is visible, and keeps blocked popup requests available for a fresh
  user-gesture retry.
- The **Open all windows** button invokes every `window.open('about:blank', …,
  'popup,…')` synchronously in its click handler. No `await`, timer or deferred
  callback is inserted before the popup calls. Browser policy may still block
  individual windows.
- Each popup receives a runtime/window-specific name token and loads
  `fleditor-uiweb-popup.js`. The host validates the exact popup `WindowProxy`,
  origin, nonce and same-origin document access before transferring a dedicated
  `MessageChannel` port.
- `docs/fleditor_site/js/fleditor-uiweb-popup.js` accepts a channel only from its
  opener and only for the matching window ID and nonce. After connecting it
  clears `window.opener`, so caller-authored page JavaScript cannot directly
  access the FLEditor window. It supports initial HTML, `evaljs`, structured
  result messages and page-authored `flat_emit(name, payload)` messages. The
  page bridge is installed before caller HTML scripts execute.
- Closing a popup reports source closure; closing one window releases only its
  own port/window. Runtime stop closes all owned windows and rejects later
  creation. Popup bootstrap and MessageChannel handshake timeouts are reported
  as retryable failures. The browser host is instantiated lazily with no popup
  or dialog side-effect when a FlatL program does not request UIWeb.
- The authorization UI is a FLEditor-owned modal with a scrollable window list,
  total count, group rejection and explicit retry for blocked popups. It does
  not render caller HTML in an internal tab or iframe.

This checkpoint is intentionally host-only. `flat_emit()` currently reaches
an FLEditor host callback; it is **not yet** forwarded into the WASM runtime or
`task.spawnFor()`. The next slice adds the FlatL/WASM command and event bridge,
then verifies it end-to-end.

Validation: `make fleditor-uiweb-smoke` and `make fleditor-smoke`.

## 15. WASM-to-runtime event ingress — Archive 681

The second UIWeb slice adds the browser-originated event ingress path, without
claiming that the public `uiweb` native module is complete yet:

- FLEditor now forwards validated host events through a dedicated
  `FleditorUiWebWasmBridge` to the active WASM module's
  `flat_wasm_uiweb_event(windowId, name, payloadJson)` export.
- The bridge accepts JSON-compatible payloads, uses `null` for an omitted
  payload, enforces the current `task.spawnFor()` event-name bound (47
  characters) and a 64 KiB JSON payload limit, and reports unavailable-runtime
  and queue-full errors rather than silently claiming delivery.
- The WASM runtime copies event name and JSON bytes into a bounded ingress
  queue (256 events / 1 MiB aggregate / 64 KiB per payload). The browser
  callback does not construct VM-owned `FlatValue` objects.
- The cooperative scheduler drains that queue, parses the JSON payload and
  publishes an ordinary event with source kind `uiweb` and source ID equal to
  `windowId`. The handler payload is an object containing `windowId` and the
  original `payload`; normal `task.spawnFor()` dispatch, queue limits and
  overflow policies remain authoritative.
- Popup close, explicit close, rejection and runtime cleanup report the
  reserved `close` event. Page-authored `flat_emit()` cannot forge `close`.
  Publishing `uiweb/close` marks that source's subscriptions closed so they can
  drain and be pruned using the existing runtime lifecycle.
- No MQ queue or second subscription API is introduced.

This slice makes the browser-to-scheduler event ingress available, but a
FlatL program cannot yet create a UIWeb window through a public native call:
the `uiweb` native registrations and WASM-to-host command path (`create`,
`start`, `html`, `evaljs`, `close`, runtime lifecycle) are the next vertical
slice. Consequently, the current tests verify the host bridge contract and the
runtime's WASM-conditional queue compilation, not a complete FlatL popup-to-
`task.spawnFor()` user program.

Validation for Archive 681:

- `make fleditor-uiweb-smoke` — host lifecycle and WASM bridge tests pass.
- `make fleditor-smoke` — FLEditor static serve smoke passes.
- `make docs` — documentation generation passes.
- `make -j2` — native build passes.
- Seven targeted existing event-broker/socket adapter cases pass:
  `bin/run_tests flvm[058-063,065,071] -v -e` (7/7).
- The `FLAT_WASM_BUILD` runtime translation unit compiles with a local
  Emscripten-header stub, and `flat_wasm.c` compiles with the same stub and
  `__EMSCRIPTEN__` feature define. A real `emcc` build and browser execution
  were not available in this environment and are not claimed.


## 16. FlatL/WASM native API bridge — Archive 682

Archive 682 adds the first public `uiweb` native API and the WASM-to-FLEditor
command path:

- Registered `uiweb.create`, `start`, `html`, `evaljs`, `close`, `stop`,
  `wait` and `state` in the native registry. The module is advertised by the
  WASM build only; native `flvm` remains free of WebView dependencies and does
  not yet advertise the module until a desktop backend exists.
- Added the task-native bridge callbacks so calls are made through the
  runtime-owned `FlatTaskNativeBridge`. The public calls therefore require a
  `FlatRuntime` task and do not directly manipulate browser objects from VM
  worker code.
- Added Emscripten host imports for the FLEditor-owned host. `create()` returns
  its numeric window ID; `start()` returns the UI handle; `html()` and `evaljs()`
  target only their explicit window ID; `close()` closes only that window.
- Added runtime `state()` values `created`, `running` and `stopped`. `wait()`
  parks the caller in a dedicated runtime wait state rather than spinning;
  `stop()` wakes those waiters after the browser host has closed its windows.
  Waiting before `start()` is rejected.
- Added host reset at the beginning of each FLEditor program run, so window IDs
  are runtime-local and a stopped UIWeb session does not prevent a later program
  run from using UIWeb. Remaining windows are silently closed on runtime teardown
  if the program exits without an explicit `uiweb.stop()`.
- Added `doc_src/natives/uiweb.md` and the WASM availability matrix. The doc
  explicitly distinguishes the implemented WASM backend from the still-pending
  Windows WebView2, Linux WebKitGTK and macOS WKWebView backends.

The approved logical UI Task remains the intended place for UI setup and
lifecycle calls. This slice uses the existing runtime task bridge but does not
yet introduce a new task-spawn syntax or enforce a dedicated UI-task role.
That scheduler-level detail remains open for the native backend integration.

Validation: `make -j2`, `make fleditor-uiweb-smoke`, `make fleditor-smoke`,
`make docs`, `make fleditor-examples-smoke`, and
`bin/run_tests flvm[058-063,065,071] -v -e` (7/7) passed.
`make fleditor-wasm` was attempted but could not run because `emcc` is not
installed in this environment. No real WASM build or browser end-to-end run is
claimed for this archive.

## 17. First FlatL multi-window application — Archive 683

Archive 683 adds `examples/advanced/uiweb/001_two_windows.fl` and its FLEditor
copy. The program spawns an ordinary child task named `#uiTask` and dedicates
that task by application convention to UIWeb setup and lifecycle. It creates
Dashboard and Details popup windows, loads caller-owned HTML into each, starts
UIWeb, and waits for shutdown.

The Dashboard button calls `flat_emit("dashboard.increment", ...)`. A
`task.spawnFor(dashboard, "uiweb", "dashboard.increment", ...)` subscription
runs a FlatL handler task, which calls `uiweb.evaljs(detailsWindow, ...)` to
update the Details popup. The Details popup's Stop button emits `ui.stop`; its
handler calls `uiweb.stop(ui)`, waking the UI task from `uiweb.wait(ui)`.

This is a practical end-to-end program for the public API shape, but it does
not yet enforce a scheduler-level special UI Task role. `#uiTask` is an
ordinary `task.spawn()` child, intentionally avoiding an invented spawn API.
The runtime's UI Task role and native desktop backends remain future work.

The first WASM-only module declaration path also needed a compiler whitelist
entry: `src/common/native_use.c` now accepts `use native uiweb` under
`FLAT_WASM_BUILD`, matching the WASM-only availability in `native_mods.c`.
Standard native compiler builds continue to reject/omit `uiweb` until a native
backend is available.

The FLEditor picker includes `advanced/uiweb/001_two_windows.fl`. Its README
explains popup permission requirements, the grouped authorization modal,
Dashboard-to-Details event delivery, and controlled shutdown.

## 18. Scheduler-level UI Task role — Archive 684

Archive 684 introduces `task.spawnUi(#block, ...)` as the explicit creator of
the runtime's single UI Task. It follows the same block lookup, exact argument
arity and deep-copy semantics as `task.spawn()`, but reserves a runtime-wide
UI-task slot. A second call is rejected with `task.spawnUi.exists`, even after
the first UI Task has reached a terminal state.

The runtime records the role on the task record. `uiweb.create()`,
`uiweb.start()` and `uiweb.wait(ui)` are restricted to that role. Ordinary
tasks, including `task.spawnFor()` handlers, can still call `uiweb.html()`,
`uiweb.evaljs()`, `uiweb.close()` and `uiweb.stop(ui)` through the runtime
bridge. This keeps popup event handlers as ordinary tasks while the UI Task
owns setup and the long-lived UI lifecycle.

The UI Task is a logical scheduler role, not an OS-thread affinity guarantee.
The native WebView backend must marshal platform operations to the OS thread
or event loop required by WebView2, WebKitGTK or WKWebView. FLEditor/WASM
continues to use the browser host/event loop. The task role does not introduce
a second scheduler or alter ordinary `task.spawn()` behavior.

The two-window example now uses `task.spawnUi()`. `doc_src/natives/task.md`
documents the new public API and its lifecycle/ownership rules. Targeted tests
cover successful coexistence with ordinary tasks and rejection of a second UI
Task after the first one has completed.


## 19. UIWeb presentation modes and window titles — Archive 685

The FLEditor host now supports two explicit modes selected in Settings: `Embedded` (default) or `Popup`. There is deliberately no `Auto` mode or automatic fallback. Embedded mode creates one sandboxed iframe per window. Desktop Embedded layout can be `tabs` or `panels`; mobile always uses horizontally scrollable tabs and only the selected iframe is visible. Hidden iframes are retained, preserving their independent DOM and JavaScript state.

The new `uiweb.title(windowId, title)` native sets the explicit window title. FLEditor uses this value for embedded tabs and panel headers and updates the popup document title in Popup mode. Preferences persist in localStorage and are snapshotted for the next run; changing Settings does not switch the presentation mode of an active session.

Embedded iframes use a sandbox with scripts and forms enabled but without `allow-same-origin`. Their opaque origin is expected; the parent transfers a dedicated `MessageChannel` only to the exact iframe window. The same per-window bridge carries HTML, evaljs, title and `flat_emit` events.


## 14. Native Windows backend foundation (Archive 686)

Plan 153 selects upstream `webview/webview` as the optional Windows WebView2 abstraction. The FlatL UI Task remains logical; native WebView instances own dedicated UI/STA threads and accept cross-thread commands through the library dispatch API. No native WebView dependency is added to the default build or WASM. The actual C++ adapter, Makefile opt-in and Windows validation are still pending.
