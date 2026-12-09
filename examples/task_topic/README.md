# Application topics (`task.topic`)

Examples for the in-runtime application event bus. See
[`doc_src/natives/task.md`](../../doc_src/natives/task.md) (section *Application topics*).

| File | Purpose |
|------|---------|
| `application_bus.fl` | `createTopic` / `createEvent` / `spawnFor` / `emit` with a handler that writes into a shared `channel` |

Run with `bin/flvm` under a scheduled runtime (FLEditor **Run**) or compile with `bin/flc` and execute through your harness that uses `flat_runtime_run_scheduled`.