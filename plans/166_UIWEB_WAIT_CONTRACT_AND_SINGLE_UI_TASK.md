# Archive 715 — UIWeb wait contract and single UI Task

## Decision

Archive 714 is intentionally ignored. Archive 715 is based on archive 713 and
keeps the original public API contract unchanged:

- Exactly one UI Task may be claimed by a FlatRuntime.
- `uiweb.create()`, `uiweb.start()` and `uiweb.wait(ui)` belong to that UI Task.
- Ordinary tasks, including `task.spawnFor()` event handlers, may use the
  supported window-targeted operations and request `uiweb.stop(ui)`.
- Ordinary tasks may not call `uiweb.wait(ui)`.
- No native UIWeb backend is changed or validated in this archive.

## Why there is no public multi-waiter example

The runtime enforces one UI Task per runtime and the UIWeb wait callback checks
`task->is_ui_task`. Therefore a public example with several independent FlatL
tasks blocked in `uiweb.wait()` would contradict the API contract. The
scheduler wake-up loop remains defensive and can scan its task list, but the
current public lifecycle has at most one eligible UIWeb waiter.

## Tests

Added `test/fleditor/uiweb_wait_contract_smoke.mjs` and wired it into
`make fleditor-uiweb-smoke`. It checks the single-UI-Task reservation, the
UI-Task-only wait guard (including the absence of a WASM bypass), the docs, and
the runnable example. Existing host and shutdown smoke tests continue to cover
final-window close and explicit stop behavior.

This is a contract/source smoke test, not a claim that multiple public FlatL
tasks can wait simultaneously. No native backend work is included.
