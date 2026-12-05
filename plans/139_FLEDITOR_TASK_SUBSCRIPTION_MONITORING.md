# Stage 139 — FLEditor Task & Subscription Monitoring

## Goal

Make graceful-shutdown blockers diagnosable by correlating active event-handler tasks with the subscription that dispatched them, and by exposing subscription queue/handler occupancy in the existing Monitoring → Tasks view. No new panel is introduced.

## Runtime telemetry

- Per-task telemetry adds `source_subscription_id`, populated only while the task is accounted as an active event handler.
- A bounded subscription snapshot reports ID, source ID/kind, event name, queued events, active handlers, configured max-active and queue capacity, cancellation request and source-closed flags.
- Snapshot reads occur under the runtime scheduler lock.
- WASM JSON bridge exports `flat_wasm_subscription_stats_json()`; maximum 64 subscriptions, with truncation reported. Existing task snapshot remains capped at 128.

## FLEditor

- Task cards show `Source subscription #N` for event-handler tasks.
- Subscription cards show source/event identity, lifecycle flags, active handlers and pending events.
- Both lists live in the existing Tasks view and retain the last runtime snapshot after disconnect.

## Boundaries

The telemetry is observational. It does not expose handler payloads, mutate subscriptions, or claim a task/subscription relationship after the handler has completed and its accounting reference has been cleared. Source labels are the runtime's existing source-kind and event-name fields.

## Validation

Run `make fleditor-task-monitoring-smoke`, `make fleditor-monitoring-smoke`, and the focused FLVM runtime tests. A full test suite is not required for this stage.
