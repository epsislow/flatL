# Plan 141 — FLEditor Task Inspector

- Separate Active, Completed and Terminated task views.
- Keep a fixed 500-record WASM task-history ring buffer.
- Record terminal state, elapsed duration, source subscription, dependency and wait reason.
- Count evictions; never grow memory dynamically.
- Gate history collection on FLEditor Monitoring preference.
- Keep native Monitoring UI out of scope.
