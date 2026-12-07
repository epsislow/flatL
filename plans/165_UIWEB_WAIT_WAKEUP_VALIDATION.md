# 165 — UIWeb wait wake-up validation

## Contract

- `uiweb.wait(ui)` cooperatively yields while the host is running.
- Closing one of several live windows emits that window's `close` event but
  leaves the host running; the UI task must remain waiting.
- Closing the final live window changes the host state to `stopped` before
  the close event is consumed by the runtime scheduler.
- Explicit `uiweb.stop(ui)` closes all windows and changes the host to stopped.
- When the runtime processes a close event, it reevaluates UIWeb waiters.
  Every eligible task with `waiting_uiweb` and `FLAT_TASK_WAITING` becomes
  runnable. Cleanup-owned and worker-owned tasks are excluded.
- Multiple waiters are handled by the scheduler's task-list traversal.

## Tests

Added `test/fleditor/uiweb_wait_shutdown_smoke.mjs` and wired it into
`fleditor-uiweb-smoke` (therefore also `make test-mjs`). It covers host
single-window close, final-window close, explicit stop, and source-level
scheduler/native wait contracts.

Run focused:
```sh
node test/fleditor/uiweb_wait_shutdown_smoke.mjs
make fleditor-uiweb-smoke
```

This smoke validates the host lifecycle and scheduler contract. A real
multi-task runtime integration test remains a separate follow-up; this source
does not claim to execute multiple FlatL UI tasks in the Node host test.
