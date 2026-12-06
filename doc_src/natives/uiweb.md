# Native module `uiweb`

`uiweb` exposes a small, explicit multi-window WebView interface to FlatL tasks.
The V1 public API is shared by the planned native desktop backend and the
FLEditor/WASM backend. **At this implementation checkpoint, only FLEditor/WASM
is linked; native desktop WebView backends are not implemented yet.**

Declare the module in each source file that uses it:

```flat
use native uiweb
```

The API requires execution inside a `FlatRuntime` task. It is not available in a
direct one-shot `flvm` VM invocation. The UI Task ownership/scheduling contract
is part of the architecture; this checkpoint wires the operations through the
existing task-native bridge but does not yet add a separate task-spawn syntax
or enforce a dedicated UI-task role.

## API summary

| Call | Returns | Behavior |
|---|---|---|
| `uiweb.create()` | NUMBER — `windowId` | Creates a logical window request; does not open a popup immediately |
| `uiweb.start()` | NUMBER — UI runtime handle | Starts UIWeb and presents the initial grouped authorization dialog |
| `uiweb.html(windowId, html)` | BOOL | Sets or replaces the HTML of exactly the specified window |
| `uiweb.evaljs(windowId, javascript)` | BOOL | Schedules JavaScript in exactly the specified open window |
| `uiweb.close(windowId)` | BOOL | Closes only the specified window |
| `uiweb.stop(ui)` | BOOL | Requests shutdown and closes the runtime's windows |
| `uiweb.wait(ui)` | BOOL | Waits until the UI runtime is stopped |
| `uiweb.state(ui)` | STRING | Returns `created`, `running` or `stopped` |

`windowId` and `ui` are positive numeric handles. The current WASM host uses
runtime-local window IDs and a single UI runtime handle (`1`). There is no
implicit active window: every operation that targets a window requires its
explicit `windowId`.

## Popup authorization and lifecycle

`create()` creates a logical request. Calls made before `start()` form the
initial authorization group. `start()` is nonblocking and displays one
FLEditor-owned modal listing the requested windows. The user must click **Open
all windows**; FLEditor then calls `window.open()` for each requested popup
synchronously within that click handler. Popup blockers can still reject
individual windows. Those windows remain retryable after the user changes
browser popup permissions and performs another click.

Calls to `create()` after `start()` create a later pending authorization group.
Additional requests made while its modal is open join that group. Popups are
real browser popup windows, not internal tabs or iframes.

`html(windowId, html)` may be called before the popup opens; the HTML is retained
and sent after the per-window MessageChannel handshake completes. It may also
replace the page HTML after the window is open. `evaljs()` requires the window
to be open. It does not choose another window if the requested one is not open.

Each popup has its own `MessageChannel`. The browser host validates the popup
source, origin and per-window nonce during setup. The popup bridge then clears
`window.opener`; page-to-host events and host-to-page commands use the dedicated
channel. The page can emit application events with:

```javascript
flat_emit('mail.selected', { id: 123 });
```

Those events are forwarded into the runtime event broker with source kind
`uiweb` and source ID equal to the originating `windowId`. Subscribe using the
existing `task.spawnFor()` API:

```flat
sub = task.spawnFor(windowId, 'uiweb', 'mail.selected', #onMailSelected)
```

The event value is an object containing `windowId` and `payload`. No separate
MQ or event-subscription API is introduced.

`state(ui)` reports `created` before `start()`, `running` after start and
`stopped` after `stop()`. `wait(ui)` cooperatively suspends while the runtime is
running and resumes after `stop()` wakes the runtime scheduler. Closing one
window does not stop the UI runtime or close other windows.

## Current host availability

| Host | Status |
|---|---|
| FLEditor/WASM | Implemented browser popup host and FlatL native bridge |
| Windows native | Planned WebView2 backend; not yet linked |
| Linux native | Planned WebKitGTK backend; not yet linked |
| macOS native | Planned WKWebView backend; not yet linked |

The WASM build does not link WebView2, WebKitGTK or other native WebView
libraries. It uses the browser's JavaScript popup and MessageChannel APIs.

## Practical two-window example

The runnable FLEditor example `examples/advanced/uiweb/001_two_windows.fl`
creates a Dashboard popup and a Details popup from a dedicated application
task. A button in Dashboard emits `dashboard.increment`; `task.spawnFor()`
delivers it to a FlatL handler task, which updates Details using
`uiweb.evaljs(detailsWindow, javascript)`. A button in Details emits `ui.stop`,
whose handler calls `uiweb.stop(ui)` and wakes the UI task waiting in
`uiweb.wait(ui)`.

Run the matching FLEditor example `advanced/uiweb/001_two_windows.fl`. Approve
both popups in the grouped authorization modal, then use the buttons in the
two windows to exercise event delivery and shutdown. See
[`examples/advanced/uiweb/README.md`](../../examples/advanced/uiweb/README.md)
for the complete steps.

In this example, `#uiTask` is a normal `task.spawn()` child dedicated by
application convention. The scheduler-level special UI Task role remains a
separate pending implementation item; this example does not claim that role
is already enforced by the runtime.
