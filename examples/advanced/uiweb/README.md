# Advanced UIWeb example

## Two popup windows and a FlatL event bridge

`001_two_windows.fl` creates two real browser popup windows from a dedicated
application task (`#uiTask`, spawned with the existing `task.spawn()` API).
The first window emits `dashboard.increment` when its button is clicked. A
`task.spawnFor()` subscription receives that event and runs a separate FlatL
handler task, which calls `uiweb.evaljs(detailsWindow, javascript)` to update
the second window. The second window emits `ui.stop`; its handler requests
`uiweb.stop(ui)`, waking the UI task from `uiweb.wait(ui)`.

### Run in FLEditor

1. Open the FLEditor examples picker and select `advanced/uiweb/001_two_windows.fl`.
2. Press **Run**.
3. In the UIWeb authorization dialog, review both requested windows and press
   **Open all windows**. Allow popups for the FLEditor origin if the browser
   blocks them.
4. In the Dashboard popup, press **Update details window**. The Details popup
   should increment its counter through a FlatL event handler.
5. In the Details popup, press **Stop UIWeb**. Both popups close and the UI task
   resumes from `uiweb.wait()`.

The popups are separate browser windows. They are not FLEditor tabs or iframes.

### UI Task note

`#uiTask` is an ordinary FlatL task created with the existing `task.spawn()`
API and dedicated by application convention. The scheduler-level special UI
Task role and native desktop WebView backends are not implemented yet; this
example exercises the current FLEditor/WASM host and public `uiweb` API.
