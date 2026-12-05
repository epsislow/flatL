# Stage 636 — Task Deadlock Diagnostics

## Goal

Classify observable task wait cycles explicitly in FLEditor Monitoring → Tasks.

## Rules

- A cycle is `DEADLOCK` only when every task in the cycle is currently `WAITING`, reports wait reason `4` (task/resource-owner dependency), and its primary `waitingOn` target is the next task in that same cycle.
- Other cycles are reported as `SUSPECT CYCLE`; they are not promoted to confirmed deadlocks.
- Timer waits, MQ delivery waits, event-handler waits and Barrier rendezvous do not create a task-to-task wait edge in this diagnostic.
- The current snapshot exposes the primary blocker only. Multi-blocker resource waits may need deeper diagnostics; this limitation is stated in the FLEditor documentation.
- The dashboard is observational only: it does not change scheduler behavior, cancel tasks, or retain an additional history.

## Implementation

- Extend `FlatRuntimeTaskTelemetry` with `wait_reason`.
- Populate the reason using the same classification used by lifecycle telemetry.
- Include `waitReason` in the WASM live task JSON.
- Classify cycle members in the FLEditor graph and show `DEADLOCK` or `SUSPECT CYCLE` labels.
- Highlight confirmed deadlocks with the danger theme color.
- Extend the dependency graph smoke test.

## Validation

- `make -j2`
- `make fleditor-task-dependency-graph-smoke`
- `make fleditor-task-inspector-smoke`
- `bin/run_tests 'flvm[22-24]' -v -e`
- `make docs`

No full test suite is run as part of this stage.
