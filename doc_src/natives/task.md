# Native task lifecycle

The `task` native module provides task execution and event-subscription
lifecycle operations. Task IDs and subscription IDs are different handles and
must not be interchanged.

## Handles

- **`taskId`** identifies one scheduled execution. A child created by
  `task.spawn()` has one task ID; each event handler execution created by a
  subscription also has its own task ID.
- **`subscriptionId`** identifies a long-lived event registration created by
  `task.spawnFor()`. One subscription can dispatch many handler tasks over its
  lifetime.

## Lifecycle operations

| API | Target | Semantics |
|---|---|---|
| `task.cancel(taskId)` | One task execution | Requests cooperative cancellation of that task. It does not stop sibling tasks or unregister the source subscription. |
| `task.stopFor(subscriptionId)` | One event subscription | Unregisters the subscription and discards queued events. It is rejected while a handler is active. |
| `task.cancelFor(subscriptionId)` | One event subscription | Stops future dispatch, discards events that have not been dispatched, and permits handlers already active to finish. |
| `task.shutdown()` | Entire runtime | Requests graceful runtime shutdown: new work is no longer admitted, subscriptions are cancelled, and active work is drained. |

Cancellation is cooperative and observed at runtime safe points. It cannot
preempt a synchronous native call that does not yield. `task.shutdown()` is an
explicit application-wide operation; normal completion of `#main` does not
implicitly cancel independent tasks or subscriptions.

## Examples

See [`examples/task_lifecycle/`](../../examples/task_lifecycle/):

- `cancel_task.fl`
- `cancel_subscription.fl`
- `graceful_shutdown.fl`

The same runnable samples are mirrored in `docs/fleditor_site/examples/task_lifecycle/`
for the browser editor.

## Choosing the operation

Use `task.cancel(taskId)` when one execution should stop but its event source
must remain active. Use `task.cancelFor(subscriptionId)` when no new handler
executions should be created but active handlers should finish. Use
`task.shutdown()` only when the whole application runtime should drain and stop.
