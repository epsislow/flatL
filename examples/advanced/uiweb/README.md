# Advanced UIWeb example

## Two UIWeb windows and a FlatL event bridge

`001_two_windows.fl` creates two independent UIWeb windows from the dedicated
UI Task (`#uiTask`, spawned with `task.spawnUi()`).
Each window receives an explicit title through `uiweb.title()`. The first window emits `dashboard.increment` when its button is clicked. A
`task.spawnFor()` subscription receives that event and runs a separate FlatL
handler task, which calls `uiweb.evaljs(detailsWindow, javascript)` to update
the second window. The second window emits `ui.stop`; its handler requests
`uiweb.stop(ui)`, waking the UI task from `uiweb.wait(ui)`.

### Run on Windows (MSYS2 UCRT64, WebView2)

1. Build with the native UIWeb backend: `make UIWEB=1 flatl` (once; needs `make fetch-uiweb-deps` if headers are missing).
2. WebView2 Runtime must be installed on the machine.
3. Use the cooperative runtime (`-r`): task spawning and UIWeb are not available in a plain one-shot VM run.

```sh
bin/flatl.exe crun -r examples/advanced/uiweb/001_two_windows.fl
```

### Run in FLEditor

1. Open the FLEditor examples picker and select `advanced/uiweb/001_two_windows.fl`.
2. Press **Run**.
3. In Settings → UIWeb, choose **Embedded** or **Popup**. Embedded is the default and displays the windows inside FLEditor. Popup displays an authorization dialog; review both windows and press **Open all windows**, allowing popups for the FLEditor origin if needed.
4. In the Dashboard window, press **Update details window**. The Details window
   should increment its counter through a FlatL event handler.
5. In the Details window, press **Stop UIWeb**. Both windows close and the UI task
   resumes from `uiweb.wait()`.

Embedded mode keeps each window in its own sandboxed iframe. Desktop can use tabs or window panels; mobile always uses horizontally scrollable tabs. Popup mode uses separate browser windows.

### UI Task note

`task.spawnUi()` assigns the runtime's single UI Task role. That task owns
`uiweb.create()`, `uiweb.start()` and `uiweb.wait(ui)`. Event handlers remain
ordinary tasks and can call `uiweb.evaljs()` or `uiweb.stop()` through the
runtime bridge. The role is logical; a future native WebView backend must
marshal platform operations to its required OS UI thread/event loop.
