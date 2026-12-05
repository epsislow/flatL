# Stage 140 — FLEditor Shutdown Diagnostics

## Goal
Expose actionable task and subscription blockers directly in the graceful-shutdown modal.

## UI
- Elapsed shutdown time and counts for active, waiting, running and ready tasks.
- Bounded task list with task ID, state/wait reason, cancellation-request flag and source subscription ID.
- Bounded subscription list with source, event, active handlers and queued events.
- Force Stop remains a separate explicit escalation; diagnostics do not cancel work.

## Data and limits
Uses the existing runtime and subscription telemetry snapshots. Task details are limited to the first 12 task records and subscription details to the first 8 active subscriptions in the modal.

## Validation
`make fleditor-shutdown-diagnostics-smoke` checks the modal contract and JavaScript syntax. No full test suite is implied.
