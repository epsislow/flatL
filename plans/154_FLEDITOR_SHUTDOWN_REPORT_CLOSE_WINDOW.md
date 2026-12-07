# 154 — FLEditor Shutdown Report & Close Window

## Goal

Keep the Stop dialog open after graceful shutdown so users can inspect how tasks terminated. Keep Force Stop available as an explicit escalation during graceful drain. Close Window becomes available only after the runtime has stopped and the asynchronous run call has returned.

## UI behavior

1. Stop requests graceful drain only.
2. The modal remains open during shutdown and refreshes bounded task/subscription diagnostics.
3. When execution returns, the modal changes to Shutdown report and summarizes Completed, Failed and Cancelled task records.
4. Each retained task record shows its final state, duration and source subscription when available.
5. Close Window closes the report dialog; it does not attempt to close the browser tab.
6. Escape cannot dismiss the dialog while the runtime is still running.
7. Force Stop remains available during graceful drain and escalates to `FLAT_RUNTIME_SHUTDOWN_CANCEL`; it is hidden only after the run call returns and the report is finalized.

## Monitoring boundary

The terminal task-history ring remains bounded at 500 records. Monitoring ON/OFF continues to control ordinary dashboard telemetry and normal task-history capture. On explicit Stop, only terminal task-history recording is temporarily enabled so the shutdown report works even when the Monitoring dashboard is OFF. Closing the report restores the task-history setting to the Monitoring preference.

## Safety and lifecycle

- The report is finalized only after the run call returns, not merely when a telemetry snapshot first says STOPPED.
- The modal is not auto-closed during run finalization.
- Closing the report does not stop or cancel anything; the runtime is already stopped.
- No unbounded task history or disk persistence is introduced.
- Force cancellation remains a runtime capability but is not offered by this Stop UI flow.

## Validation

- JavaScript syntax check.
- Shutdown modal, shutdown diagnostics and task lifecycle smoke tests.
- Example smoke test.
- Native build and targeted FLVM tests.
- Documentation generation.
- WASM build should be run on an Emscripten-enabled host.
