# 112 — FLEditor Cooperative Execution Stop

## Goal

Allow a user to stop a running FLEditor program without reloading the editor or abandoning the project.

## Design

- The Run control changes to Stop while the WASM entry is active.
- JavaScript calls the guarded `flat_wasm_request_cancel()` export. It rejects calls when no run is active.
- `flat_runtime_run_scheduled()` observes the request between scheduler quanta and requests `FLAT_RUNTIME_SHUTDOWN_CANCEL`. Existing runtime cancellation owns task cancellation, waiter cleanup and subscription teardown.
- A pending terminal input prompt is woken with `FLAT_IO_PANIC_CANCEL`.
- The Run control returns to its idle state only after the scheduled runtime has completed cleanup.

## Boundary

This is cooperative cancellation. It works while the browser can regain control during scheduler/Asyncify yields. It cannot interrupt a synchronous native/WASM call that never yields to the browser event loop. A true hard-stop for arbitrary CPU-bound code would require running the VM in a dedicated Worker and terminating/recreating that Worker, with a corresponding design for project state and virtual network lifecycle.

## Validation

- Runtime cancellation lifecycle tests: `bin/run_tests flvm[38-46]`.
- FLEditor source regression checks: `make fleditor-examples-smoke`.
- Native build/docs/editor smoke checks.
- A real Emscripten build and interactive browser test remain required when `emcc` is available.
