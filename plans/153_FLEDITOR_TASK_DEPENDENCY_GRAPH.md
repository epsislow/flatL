# Stage 635 — FLEditor Task Dependency Graph

## Goal

Expose current task-to-task wait relationships in the existing Monitoring → Tasks section without adding another panel or changing FlatL task semantics.

## Implementation

- Reuse the live runtime task snapshot and its existing `waitingOn` field.
- Render one compact node per active task, including its state and dependency target.
- Reuse Task Inspector navigation from graph nodes.
- Detect directed cycles among task IDs present in the same live snapshot.
- Describe cycles as dependency cycles, not definitive deadlocks; targets outside the snapshot are explicitly marked.
- Keep the graph ephemeral and bounded by the existing live task telemetry limit. No second history buffer is introduced.

## Validation

- Standalone smoke test verifies the UI contract, graph rendering, cycle qualification, navigation, and styling.
- JavaScript syntax check.
- Native build and documentation generation.
- No full test suite is required for this stage.
