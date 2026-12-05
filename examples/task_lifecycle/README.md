# Task lifecycle examples

These runnable FlatL programs demonstrate the distinction between an event
subscription and an individual task execution:

- `cancel_subscription.fl` — `task.cancelFor(subscriptionId)` stops future
  dispatches while allowing handlers already running to finish.
- `cancel_task.fl` — `task.cancel(taskId)` requests cancellation of one task;
  it does not unregister an event subscription or cancel sibling tasks.
- `graceful_shutdown.fl` — `task.shutdown()` requests graceful shutdown of the
  runtime, including cancellation of event subscriptions and draining active
  work.

IDs are runtime-local opaque numeric handles. A `taskId` identifies one task
execution. A `subscriptionId` identifies a long-lived event registration that
may create many task executions.

Run compiler checks with `bin/flc -o /tmp/example.fb examples/task_lifecycle/<file>.fl`.
The examples requiring a live event source need a runtime host that publishes
matching events; the cancellation call itself can be inspected without one.
