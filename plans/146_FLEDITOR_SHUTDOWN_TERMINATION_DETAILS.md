# 146 — FLEditor Shutdown Report: Termination Details

## Goal

Expose the termination information already retained in each task's `FlatVmResult`
through the existing bounded WASM task-history telemetry and show it in the
FLEditor Shutdown Report.

## Decisions

- Preserve the existing task state and scheduler semantics.
- Export the numeric `FlatTermination` value and the VM diagnostic string.
- Keep the 500-entry bounded task-history ring; no persistent storage or unbounded
  allocations.
- Escape diagnostic text as JSON in the WASM bridge and as HTML in FLEditor.
- Display a termination label and a diagnostic only when the runtime actually
  supplies one.
- Do not infer a shutdown-caused cancellation from a generic `CANCELLED` state.
  Graceful shutdown drains tasks; attribution requires explicit runtime evidence.
- Monitoring OFF continues to capture only the bounded terminal history while
  the shutdown report is active.

## Validation

- Native build and focused FLEditor smoke tests.
- WASM rebuild and browser smoke tests where Emscripten is available.
- Documentation generation and archive integrity.
