# Native module `uiweb`

`uiweb` exposes a small, explicit multi-window WebView interface to FlatL tasks.
The V1 public API is shared by the planned native desktop backend and the
FLEditor/WASM backend. **At this implementation checkpoint, FLEditor/WASM is the only complete backend.
The Windows/WebView2 native backend is being developed as an optional feature;
Linux/WebKitGTK and macOS/WKWebView remain planned.**

Declare the module in each source file that uses it:

```flat
use native uiweb
```

The API requires execution inside a `FlatRuntime` task. It is not available in a
direct one-shot `flvm` VM invocation. Create the runtime's dedicated UI Task
with `task.spawnUi()`. That task must perform `uiweb.create()`,
`uiweb.start()` and `uiweb.wait(ui)`. Ordinary tasks, including
`task.spawnFor()` handlers, may update titles, content, JavaScript and close windows, and request
`uiweb.stop(ui)` through the runtime bridge.

## API summary

| Call | Returns | Behavior |
|---|---|---|
| `uiweb.create()` | NUMBER — `windowId` | Creates a logical window request; presentation begins when the UI runtime starts |
| `uiweb.start()` | NUMBER — UI runtime handle | Starts UIWeb using the FLEditor presentation mode selected in Settings |
| `uiweb.html(windowId, html)` | BOOL | Sets or replaces the HTML of exactly the specified window |
| `uiweb.title(windowId, title)` | BOOL | Sets the window title; FLEditor uses it for popup titles and embedded tab/panel labels |
| `uiweb.evaljs(windowId, javascript)` | BOOL | Schedules JavaScript in exactly the specified open window |
| `uiweb.close(windowId)` | BOOL | Closes only the specified window |
| `uiweb.stop(ui)` | BOOL | Requests shutdown and closes the runtime's windows |
| `uiweb.wait(ui)` | BOOL | Waits until the UI runtime is stopped |
| `uiweb.state(ui)` | STRING | Returns `created`, `running` or `stopped` |

`windowId` and `ui` are positive numeric handles. The current WASM host uses
runtime-local window IDs and a single UI runtime handle (`1`). There is no
implicit active window: every operation that targets a window requires its
explicit `windowId`.

## Presentation mode and lifecycle

FLEditor Settings exposes an explicit UIWeb presentation mode. There is no
`Auto` mode and no automatic fallback between the two choices:

- **Embedded** (default) creates one sandboxed iframe per `windowId` inside the
  FLEditor UIWeb workspace. It does not call `window.open()` and does not show
  the popup authorization dialog.
- **Popup** creates real, separate browser popup windows. Calls made before
  `start()` form the initial authorization group. `start()` is nonblocking and
  displays one FLEditor-owned modal listing the requested windows. The user
  must click **Open all windows**; FLEditor then calls `window.open()` for each
  requested popup synchronously within that click handler. Popup blockers can
  still reject individual windows. Those windows remain retryable after the
  user changes browser popup permissions and performs another click.

For Embedded mode, desktop layout can be configured as **Tabs** (one visible
iframe at a time) or **Window panels** (all windows visible in a responsive
panel grid). On mobile, Embedded mode always uses horizontally scrollable tabs
and shows one iframe at a time. Switching tabs hides rather than destroys the
other iframe, preserving each window's DOM and JavaScript state. The workspace
header's **Back to editor** action hides the UIWeb workspace without closing its
windows or unloading their iframes. While embedded windows remain open, the
editor toolbar exposes **UIWeb windows** to restore the workspace. `title()` sets
the label used by tabs and panel headers.

Calls to `create()` after `start()` create another window in the already
selected presentation mode. In Popup mode, later requests create a new pending
authorization group; requests made while its modal is open join that group.
Embedded windows require no popup authorization dialog.

`html(windowId, html)` may be called before a window is presented; the HTML is retained
and sent after the per-window MessageChannel handshake completes. It may also
replace the page HTML after the window is open. `evaljs()` requires the window
to be open. It does not choose another window if the requested one is not open.

Each popup or iframe has its own `MessageChannel`. Popup setup validates the popup source, origin and per-window nonce. Embedded iframes use a sandbox without `allow-same-origin`; their opaque origin is expected, and the host transfers the dedicated port only to the exact iframe window. Page-to-host events and host-to-page commands use that per-window channel. The page can emit application events with:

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
| FLEditor/WASM | Implemented popup and sandboxed embedded iframe hosts, settings, and FlatL native bridge |
| Windows native | Optional WebView2 adapter and build selection implemented; real Windows runtime validation pending |
| Linux native | Planned WebKitGTK backend; not yet linked |
| macOS native | Planned WKWebView backend; not yet linked |

The ordinary native build does not link WebView2, WebKitGTK or other native WebView
libraries. The planned Windows backend will be opt-in and use the upstream
`webview/webview` C/C++ abstraction over WebView2. Windows requires a
C++14-capable toolchain and the Microsoft Edge WebView2 Runtime. See
[Plan 153](../../plans/153_UIWEB_NATIVE_WINDOWS_WEBVIEW2.md).

The WASM build does not link WebView2, WebKitGTK or other native WebView
libraries. It uses the browser's JavaScript, sandboxed iframe, popup and
MessageChannel APIs.

## Practical two-window example

The runnable FLEditor example `examples/advanced/uiweb/001_two_windows.fl`
creates a Dashboard window and a Details window from a task created with
`task.spawnUi()`. A button in Dashboard emits `dashboard.increment`; `task.spawnFor()`
delivers it to a FlatL handler task, which updates Details using
`uiweb.evaljs(detailsWindow, javascript)`. A button in Details emits `ui.stop`,
whose handler calls `uiweb.stop(ui)` and wakes the UI task waiting in
`uiweb.wait(ui)`.

Run the matching FLEditor example `advanced/uiweb/001_two_windows.fl`. Select
Embedded or Popup in Settings → UIWeb. In Popup mode, approve both windows in
the grouped authorization modal. Then use the buttons in the two windows to
exercise event delivery and shutdown. See
[`examples/advanced/uiweb/README.md`](../../examples/advanced/uiweb/README.md)
for the complete steps.

In this example, `#uiTask` is created with `task.spawnUi()`. The scheduler
records the dedicated role and enforces one UI Task per runtime. It is a
logical FlatL task role; platform-specific UI thread affinity remains the
responsibility of the native WebView backend.

## Native backend status

The native runtime calls an internal platform backend contract declared in
`include/flat_uiweb_native.h`. The default build links a disabled stub: it does
not create threads, windows, or GUI resources, and reports that the native
backend is not enabled. This keeps ordinary `flvm` builds independent of
WebView2 and C++ dependencies. The Windows adapter is available as an optional build backend; native `uiweb`
is enabled only in binaries built with `UIWEB=1` and only when the WebView2
Runtime can be initialized. FLEditor/WASM behavior is unchanged.

### Optional Windows build

The Windows adapter can be selected explicitly at build time. There is only
one VM executable name and output path: `bin/flvm` on POSIX or `bin/flvm.exe`
on Windows. `UIWEB` selects which implementation is linked into that executable;
it does not create a second runtime or a `flvm-uiweb` binary.

The default remains `UIWEB=0`, which links the disabled C stub and does not
invoke a C++ compiler or require WebView headers. On Windows/MSYS2 UCRT64, fetch the upstream headers once (requires `curl` and
`unzip` on `PATH`), then build:

```sh
make fetch-uiweb-deps   # webview 0.12.0 + Microsoft.Web.WebView2 NuGet headers
make UIWEB=1 flvm       # same bin/flvm.exe, with native WebView2 enabled
make UIWEB=0 flvm       # same bin/flvm.exe, standard build (default)
```

`make rebuild UIWEB=1` runs `fetch-uiweb-deps` automatically when the adapter
object is built.

Switching `UIWEB` updates a build-configuration stamp and relinks the same
output path, preventing Make from accidentally leaving the executable from the
previous mode. `make clean` also removes that stamp.

The Makefile compiles `src/platform/flat_uiweb_native_windows.cpp`, excludes
the disabled stub, and links the C++ runtime plus the Windows libraries listed
by upstream webview. `WEBVIEW_ROOT` and `WEBVIEW2_INCLUDE` can override the
default dependency paths. `UIWEB=1` is rejected on non-Windows hosts. The
WASM build remains on its browser host and never includes the native adapter.

This is build selection and link integration, not proof of a real WebView2
runtime launch: that still requires a Windows/MSYS2 build and a machine with
the WebView2 Runtime installed. The mock adapter test remains useful for
manager lifecycle and callback behavior, but cannot validate browser rendering
or the installed runtime.

### Windows adapter implementation status

The optional Windows adapter source now exists at
`src/platform/flat_uiweb_native_windows.cpp`. It creates each WebView instance
on its owning thread, runs the WebView message loop there, and uses the
WebView dispatch mechanism for commands from FlatL tasks. It supports initial
and dynamic windows, HTML/title/JavaScript updates, close, stop and wait.

The adapter now binds the JavaScript `flat_emit(name, payload)` function in
each native WebView. The binding validates the event name and payload shape,
then forwards the JSON payload through the configured `FlatUiWebNativeConfig`
callback. The callback runs on the WebView thread and must only enqueue/copy
the event; it must not execute FlatL tasks or call the scheduler directly.
WebView commands are dispatched to the owning UI thread, and the manager no
longer holds its global registry mutex while calling WebView operations.

The runtime now configures the native adapter callback for each native run.
The callback copies event name and JSON payload into the same bounded ingress
queue used by the browser host. The queue is limited to 256 events, 1 MiB of
queued payload data, and 64 KiB per payload. Overflow or shutdown rejects the
new event; the callback never constructs FlatValues or invokes FlatL code.

The scheduler drains this queue before dispatching ordinary event handlers.
It parses the JSON payload and publishes the event through the standard
`task.spawnFor(windowId, 'uiweb', eventName, ...)` event path. A final-window
`close` event also wakes a UI Task blocked in `uiweb.wait(ui)`. Explicit
`uiweb.stop(ui)` continues to stop/join the backend and wake the waiting UI
Task. Runtime destruction joins the native backend before releasing runtime
resources and frees any remaining queued events.

The Windows adapter treats window startup as a lifecycle transition rather
than considering a window open as soon as its WebView object is constructed.
It publishes `WINDOW_OPEN` only from a callback dispatched through the WebView
message loop. This prevents `close()` or `stop()` from calling `terminate()`
before the native message loop has started, which could otherwise lose the
termination request and leave a join blocked indefinitely. A close/stop request
received during `WINDOW_STARTING` is recorded and consumed by that UI-thread
callback. Per-window joins are serialized so concurrent `close()` and `stop()`
requests cannot call `std::thread::join()` simultaneously.

The adapter is still not linked into the normal `flvm` target. The default
build remains independent of WebView2 and continues to use the disabled stub;
the runtime callback is configured only when the optional native backend
reports itself available. The opt-in Windows build integration and real
WebView2 validation remain separate work.

The focused `make test-uiweb-native-manager-mock` target tests manager lifecycle,
including close/stop racing WebView construction and concurrent join attempts,
and the `flat_emit` callback contract against a mock WebView API; it does not
replace a real MSYS2/WebView2 build or GUI test. On Windows,
`make uiweb-native-windows-compile` checks the real upstream WebView and
WebView2 headers and compiles the adapter object without linking it into
`flvm`.
