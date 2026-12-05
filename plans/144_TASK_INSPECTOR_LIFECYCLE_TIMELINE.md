# Stage 632 — Task Inspector Lifecycle Timeline

## Goal

Expose a compact, trustworthy lifecycle timeline for retained terminal tasks in
FLEditor, including time spent waiting and the recorded wait reason.

## Design

- Record lifecycle state transitions only in `FLAT_WASM_BUILD` and only while
  Monitoring is enabled.
- Keep a fixed 16-event ring per task. When it fills, retain the newest events
  and increment `eventsDropped`; no unbounded allocations are introduced.
- Include the retained transition list in the existing bounded 500-task history
  snapshot. Each event stores elapsed monotonic milliseconds from task creation,
  state, and wait reason for WAITING transitions.
- Preserve the existing task states and FlatL value types. This is diagnostic
  telemetry, not a new language-level task API.
- The inspector calculates waiting duration from WAITING-to-next-transition
  intervals and displays a compact ordered timeline.
- Monitoring OFF suppresses transition capture; the runtime scheduler remains
  unchanged.

## Limits and interpretation

- The timeline is best-effort diagnostic history, not a durable event log.
- At most 16 transitions are retained per task; earlier transitions are
  counted as dropped.
- The 500-task terminal history limit remains unchanged.
- Elapsed values are monotonic milliseconds relative to task creation, not wall
  clock timestamps.
- Wait duration is computed only from recorded WAITING intervals. A missing
  transition due to the per-task event limit can make the displayed total
  incomplete; the UI exposes the dropped-event count.

## Validation

Run `make fleditor-task-inspector-smoke` and the focused runtime tests selected
for any scheduler changes. Do not run the full suite by default. A real WASM
build and browser run are required to validate the complete telemetry path.
