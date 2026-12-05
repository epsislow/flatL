# FLEditor Runtime and Tasks Telemetry

## Scope

Expose runtime lifecycle and task scheduler state to the existing Monitoring panel without creating new panels or changing FlatL value types.

## WASM contract

`flat_wasm_runtime_stats_json()` returns aggregate runtime counters and up to 128 task records. Aggregate values include task totals by lifecycle state, Channel/MQ/subscription counts, active runs, scheduler-active turns and runtime lifecycle. Per-task records include ID, state, wait target, cancellation request, timer wait, MQ delivery and event-handler accounting. `truncated` is true when more than 128 task records exist.

The snapshot is read under the runtime scheduler lock. It is valid only while the current FLEditor run runtime exists. The UI retains the last sample after the run ends; it does not claim that stopped task records are still live.

## UI

Runtime shows aggregate state and scheduler/runtime counters. Tasks shows one compact card per sampled task. Both views poll once per second only while selected.

## Measurement boundaries

These are lifecycle/count snapshots, not CPU-time or per-task memory measurements. Scheduler-active is the runtime's current active scheduler-turn count, not a utilization percentage.
