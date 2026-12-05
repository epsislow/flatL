# Plan 140 — FLEditor Monitoring Settings

## Goal
Persistent FLEditor Settings switch to pause/resume dashboard telemetry collection.

## Behavior
- Settings → Monitoring → Enable Monitoring.
- Preference persists in localStorage; default ON preserves existing behavior.
- OFF stops periodic dashboard polling and snapshot requests.
- Monitoring panel stays present and reports that collection is paused.
- ON resumes collection for the selected section.
- Runtime counters required by program behavior are not disabled.

## Scope boundary
Editor-side control only. No native Monitoring UI. Does not claim to disable native
runtime instrumentation; native telemetry controls require a separate runtime audit.
