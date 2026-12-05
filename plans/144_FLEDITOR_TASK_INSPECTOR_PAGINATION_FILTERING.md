# Plan 144 — Task Inspector pagination and filtering

## Scope
- Keep the existing fixed 500-record WASM history ring buffer and its eviction counter.
- Render terminal task history in pages of 25; only the current page is added to the DOM.
- Filter by task ID substring and exact source subscription ID.
- Sort by newest/oldest completion order or duration ascending/descending.
- Preserve Active, Completed and Terminated categories and the existing task detail view.
- Keep filtering and pagination in FLEditor; no new FlatL value types, runtime history allocation, or native Monitoring UI.

## Completion-order semantics
The runtime history API returns records in ring-buffer insertion order (oldest retained first). The UI reverses that order for the default newest-first view. No wall-clock timestamp is introduced; ordering is based on the runtime's recorded completion sequence.

## Validation
Run the focused `task_inspector_smoke.mjs` check and `make docs`. Do not run the full test suite for this UI-only stage.
