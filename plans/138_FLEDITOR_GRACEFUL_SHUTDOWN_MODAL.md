# 138 — FLEditor Graceful Shutdown Modal

## UX contract

- Pressing Stop opens a blocking shutdown modal and requests `FLAT_RUNTIME_SHUTDOWN_DRAIN`.
- The runtime stops accepting new task/event work and closes event admission sources. Queued, undispatched events are discarded; already-dispatched handlers are allowed to finish.
- The modal polls runtime telemetry and shows lifecycle, active task count, and subscription count.
- The modal cannot be dismissed with Escape while the run is active and closes automatically when the run finishes.
- Force Stop escalates to `FLAT_RUNTIME_SHUTDOWN_CANCEL`, wakes pending terminal input, and clearly warns that active work can be interrupted.
- Force Stop is a deliberate action in the same modal; no second confirmation is required.

## WASM bridge

`flat_wasm_request_shutdown(1)` requests graceful DRAIN and `flat_wasm_request_shutdown(2)` requests forced CANCEL. The runtime bridge targets only the active FLEditor program runtime; the persistent Remote Tunnel runtime is not affected. The legacy `flat_wasm_request_cancel()` export remains available.

## Validation

- `test/fleditor/shutdown_modal_smoke.mjs` checks the UI and WASM bridge contract.
- Run JavaScript syntax checks and the focused smoke test.
- Build the WASM target when Emscripten is available.
