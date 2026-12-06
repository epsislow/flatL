# 152 — UIWeb: Multi-window WebView Runtime and FlatL Event Bridge

## Status

**Architecture direction approved; design checkpoint only. Implementation is explicitly scheduled after MQ V1.** This plan records the initial `uiweb` scope and the decisions made during the architecture discussion. No UIWeb runtime, native backend, public API or tests are implemented by this plan.

## 1. Purpose and module family

`uiweb` is the first member of a possible `ui*` module family. It embeds an external system WebView and exposes a small bridge between the browser page and FlatL tasks. It is not a native widget toolkit and must not be named simply `ui`.

Potential future siblings such as `uiwin` (native Windows UI) or `uibash` (terminal UI) are separate ideas and are not part of this plan. The existing `dom` module is a native HTML parser; it is not the live DOM of an embedded browser.

## 2. Core design

- One `uiweb` runtime handle owns one GUI event loop/thread and any number of windows.
- Each window has its own stable `windowId` and WebView/page state.
- The GUI thread owns all backend WebView objects. FlatL tasks and native workers never call WebView APIs directly.
- Commands issued by FlatL are queued and executed by the GUI thread. Calls such as `uiweb.html()` and `uiweb.eval()` must not directly manipulate a WebView from the caller's thread.
- UI lifecycle is explicit. Starting UIWeb must not block the FlatL program or create a hidden FlatL task.
- The initial backend target is a native desktop WebView (Windows WebView2, Linux WebKitGTK, macOS WKWebView where supported). Backend-specific APIs may differ, but the public FlatL contract should remain consistent.

## 3. Proposed V1 API shape

Names and signatures are a design proposal to be finalized during implementation:

```flat
uiweb.create() -> win1
uiweb.create() -> win2

uiweb.html(win1, html)
uiweb.eval(win1, javascript)

uiweb.start() -> ui
uiweb.state(ui)
uiweb.stop(ui)
uiweb.wait(ui)

uiweb.close(win1)
```

Semantics:

- `uiweb.create()` creates a window and returns its handle. It does not create a separate UI runtime or event loop.
- `uiweb.html(windowId, html)` loads caller-provided HTML into that window.
- `uiweb.eval(windowId, javascript)` schedules JavaScript execution in that window.
- `uiweb.start()` starts the single UI runtime/event loop on its dedicated GUI thread and returns a runtime handle once startup succeeds. It is a start operation, not a blocking `run forever` call.
- `uiweb.stop(ui)` explicitly requests shutdown of the whole UI runtime and its windows.
- `uiweb.wait(ui)` explicitly waits for shutdown completion.
- `uiweb.state(ui)` reports lifecycle state.
- `uiweb.close(windowId)` closes only that window; it does not stop the whole runtime.
- Stopping UIWeb does not implicitly stop unrelated FlatL tasks.

The runtime may be started once for multiple windows. Creating a window must not imply creating another event loop. Exact rules for creating/closing windows before and after `start()` will be fixed in the implementation contract. In the browser/WASM backend, `start()` maps to the browser-hosted UI runtime lifecycle; it does not create a native GUI thread.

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

No task receives direct access to WebView objects. All cross-thread UI operations go through the UI command queue and GUI thread.

## 7. Lifecycle and shutdown requirements

- UIWeb owns an explicit runtime handle and explicit window handles.
- No hidden FlatL task is created to represent the UI loop.
- The GUI thread is a runtime-managed native service thread, separate from ordinary FlatL worker slots.
- `stop()` requests orderly UI shutdown; `wait()` joins/awaits completion; `state()` exposes progress.
- Closing one window must not implicitly close other windows.
- Stopping the runtime closes all remaining windows and terminates the GUI loop in a controlled manner.
- UI shutdown does not implicitly cancel or stop unrelated FlatL tasks. Their subscriptions and behavior after a source/window closes must follow explicit `task.spawnFor()` source-closure semantics, to be specified and tested.
- Startup failure, partial window creation, command-queue saturation and shutdown races require deterministic cleanup and error reporting.

## 8. V1 non-goals

- Automatic JavaScript generation or control binding.
- Native FlatL UI controls, widget toolkit or layout API.
- DOM node handles or live browser DOM manipulation API.
- HTML/component framework or CSS framework.
- Automatic interception/conversion of every click, form submit or input change.
- Multiple independent UI runtimes in one FlatRuntime unless a later requirement justifies them; V1 is one UI runtime with multiple windows.
- Direct WebView calls from FlatL worker threads.
- Blocking GUI callbacks while waiting for FlatL tasks.

## 9. Implementation order and dependency

**Current priority: begin UIWeb V1 now, starting with the FLEditor/WASM browser backend.** This reflects the user's latest direction and supersedes the earlier sequencing rule that UIWeb must wait for all MQ V1 work to finish. UIWeb must remain decoupled from MQ internals: event delivery uses the existing `task.spawnFor()` machinery directly. MQ can continue independently where needed.

1. Prove the browser host/page lifecycle, grouped popup authorization and per-window `MessageChannel` transport in FLEditor.
2. Add the FlatL/WASM `uiweb` API and event-source bridge in small vertical slices, with deterministic host-side tests.
3. Prove `flat_emit()` delivery through `task.spawnFor()`, then `html()`/`eval()` routing and close/stop cleanup.
4. Treat the native desktop WebView backend as a later backend after the browser contract is proven.
5. Consider DOM/control helpers only as a separate later design, after the basic WebView, multi-window lifecycle and event bridge are proven.

## 10. Initial proof of concept and validation targets

The first working proof should demonstrate, on the selected FLEditor/WASM browser backend:

1. A FlatL program creates at least two windows.
2. It loads custom HTML containing CSS in `<style>` and user-authored JavaScript.
3. `uiweb.start()` returns while FlatL execution continues.
4. A button listener calls `flat_emit()` and a `task.spawnFor()` handler receives the event with the correct `windowId` and payload.
5. A native navigation callback observes and applies an allow/block decision without waiting for a FlatL worker.
6. A FlatL task calls `uiweb.eval()` to update a selected window, with the operation executed on the GUI thread.
7. Closing one window leaves the other open.
8. `uiweb.stop()` followed by `uiweb.wait()` shuts down the UI runtime cleanly while unrelated FlatL tasks follow their own lifecycle.

Tests should cover bounded event handoff, queue overflow behavior, event payload ownership, window/runtime handle lifetime, startup rollback, close/stop races, worker-pool mode and cooperative WASM/native build boundaries where supported. The first native desktop backend and its dependency/build setup must be verified before promising cross-platform parity.

## 11. FLEditor/WASM browser backend

The browser backend reuses the same public `uiweb` concepts but maps native windows
to separate browser tabs. FLEditor remains a static/serverless host page; this path
must not require a local server, FLT1 relay, WebSocket connection or
`BroadcastChannel` for communication between the host and UIWeb pages.

### 11.1 Host and page topology

- FLEditor's JavaScript is the browser UI host; FlatL runs inside its existing
  WASM runtime.
- Each UIWeb window is opened as a separate browser tab, not an iframe.
- The host creates a dedicated `MessageChannel` for each child tab and transfers
  one port to that page. Each window therefore has an isolated communication
  channel, and messages are routed by the associated `windowId`.
- Commands such as `uiweb.html()` and `uiweb.eval()` travel from FlatL WASM to
  the FLEditor host and then over that window's port. `flat_emit(name, payload)`
  travels in the opposite direction: page → host → WASM bridge → FlatL event
  source → `task.spawnFor()` handlers.
- The host is responsible for tab creation, port setup, message validation,
  routing, and cleanup when a tab closes or its runtime stops. No server or
  network transport is introduced for this local host/page bridge.

Only pages created and controlled by UIWeb can expose the `flat_emit()` bridge.
Arbitrary external websites are outside the V1 contract: browser same-origin
protections prevent FlatL from injecting the bridge into or inspecting unrelated
external pages.

### 11.2 Grouped popup authorization

FLEditor's Run action initializes WASM asynchronously, so UIWeb window requests
may arrive after the original Run click's transient browser user activation has
expired. The host must not assume it can open tabs at that later point. Instead,
it collects pending window requests and presents one grouped authorization
dialog. The user's click on the dialog's **Open all** action is the explicit
browser user gesture used to call `window.open()` for the pending tabs.

- One dialog represents all windows pending at the time it is displayed; the
  user approves or rejects the group in one action, not one window at a time.
- The list of requested windows is in a vertically scrollable region with a
  bounded maximum height, so large groups remain usable. The dialog displays
  the total number of requested windows and an action such as **Open all (N)**.
- If a caller-provided title is supported by the final API, it is shown when
  present. The proposed `uiweb.title(windowId, title)` name/signature is not yet
  approved and remains an open API detail. If no title is supplied, use
  deterministic generic names `Window1`, `Window2`, … `WindowN`, assigned in
  window-creation order for the runtime. Duplicate custom titles remain separate
  entries.
- One approval opens all windows in that pending group. One rejection rejects
  all windows in that group. Windows requested later form a new pending group
  and require a new explicit approval.
- The browser may still block some or all `window.open()` calls due to its own
  popup policy or settings. The host must detect failed opens, report which
  windows were blocked, retain enough state for an explicit retry action, and
  never claim that approval guarantees every tab was opened.
- A window remains pending until approved/opened or rejected. Commands sent to a
  rejected or popup-blocked window return a deterministic window-state error;
  they must not hang the scheduler.

The approval dialog is a FLEditor host UI, not an HTML page supplied by the
FlatL program. The program can supply optional window titles but cannot bypass
the user's grouped authorization.

### 11.3 Browser-specific lifecycle and security

- Each child tab is initialized with its transferred `MessagePort`; the host
  associates that port with the stable `windowId`. The implementation must
  validate the initial handshake and avoid trusting arbitrary messages from
  unrelated windows.
- Closing a child tab closes its bridge endpoint and publishes the appropriate
  UIWeb window/source-closure lifecycle event. Runtime stop closes all owned tabs
  where the browser permits it and releases all ports and pending requests.
- Popup creation and `MessageChannel` transfer must be proven in the actual
  FLEditor deployment mode, including its static `file://`/served-origin use
  cases where applicable. Do not assume identical origin behavior across modes.
- The bridge copies and validates message data at the JS/WASM boundary; it must
  not retain browser-owned objects or pointers in VM values.


### 11.4 Browser runtime lifecycle and lazy behavior

- A program that does not use `uiweb` must not cause FLEditor to open any tab,
  show an authorization dialog, or initialize a visible UIWeb window. Merely
  loading/initializing the WASM runtime must never pre-open browser windows.
- `uiweb.create()` creates a logical window request/handle. In the browser
  backend it does not call `window.open()` immediately, because the call may
  occur after asynchronous WASM startup and outside transient user activation.
- HTML/title/initial page setup can be associated with the logical window while
  it is pending. Actual tab creation is deferred until the user explicitly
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

The grouped authorization behavior is approved, but the exact batch-sealing
point is not yet finalized. The dialog must represent one complete group, not
flash once for every `uiweb.create()` call. `uiweb.start()` is a natural
possible boundary for the initial set of windows created before runtime start;
windows requested after the runtime is already active would form a later group.
Confirm this lifecycle rule before implementation rather than silently
assuming it.

The title setter is also not final: `uiweb.title(windowId, title)` is a
proposal only. The confirmed behavior is the grouped list, preserving duplicate
custom titles as separate windows, and deterministic `Window1`…`WindowN`
fallback labels in creation order when no title is supplied.

## 12. UIWeb browser/WASM proof of concept and validation targets

The FLEditor/WASM implementation should demonstrate:

1. A FlatL program requests multiple UIWeb windows without opening tabs before
   the user has authorized them.
2. FLEditor displays one grouped dialog for all currently pending windows,
   with a scrollable list, total count, optional custom titles and deterministic
   `Window1`…`WindowN` fallback names.
3. A single explicit approval action attempts to open all pending tabs; rejection
   rejects the whole group. Browser-blocked tabs are reported and can be retried
   through a fresh user gesture.
4. Each opened tab receives its own `MessageChannel` port and can exchange
   messages with the WASM host without a server, WebSocket, FLT1 or
   `BroadcastChannel`.
5. A page-authored JavaScript listener calls `flat_emit()` and the event reaches
   the correct FlatL `task.spawnFor()` handler with the right `windowId` and
   payload.
6. FlatL can issue `uiweb.html()`/`uiweb.eval()` commands to the correct tab, and
   closing a tab or stopping UIWeb releases its bridge resources cleanly.
7. External unrelated websites are not treated as bridge-enabled UIWeb pages.

The native desktop backend and browser/WASM backend may have different platform
mechanics, but they must preserve the same FlatL-facing window, event and
lifecycle contract wherever the host platform supports it.
