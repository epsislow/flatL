# Plan 155 — FLEditor UIWeb Last-Window Shutdown and Force Stop

## UIWeb host lifecycle

- Closing one UIWeb window leaves the host running while any other window remains live.
- Closing the final live window after `uiweb.start()` transitions the browser host to `stopped`.
- The final window's `close` event remains queued for the runtime scheduler. When the scheduler dispatches it, `runtime_uiweb_wake_waiters()` observes host state `stopped` and wakes the UI Task blocked in `uiweb.wait(ui)`.
- Explicit `uiweb.stop(ui)` continues to close all windows and stop the host.

## FLEditor shutdown controls

- Graceful Stop requests `FLAT_RUNTIME_SHUTDOWN_DRAIN`.
- Force Stop remains visible during graceful shutdown and requests `FLAT_RUNTIME_SHUTDOWN_CANCEL` (mode 2).
- Force Stop wakes pending terminal input and clearly warns that active work may be interrupted.
- Once the run call returns, the modal becomes the shutdown report, hides Force Stop and exposes Close Window.

## Validation

- UIWeb host smoke covers closing one of two windows and closing the final window.
- Shutdown modal smoke covers Force Stop visibility and cancellation request.
- Run JavaScript syntax checks and targeted FLEditor smoke tests.
