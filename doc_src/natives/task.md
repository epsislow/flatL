# Native module `task`

The `task` module creates and coordinates runtime-owned FlatL task executions
and long-lived event subscriptions. It is available only while code is running
inside a `FlatRuntime` task scheduler; direct one-shot VM execution does not
provide the task bridge required by these functions.

Declare it in each source file that uses it:

```flat
use native task
```

Task execution is cooperative. A task yields at scheduler safe points; a
synchronous native call that does not yield cannot be preempted. Native hosts
may run the scheduler with a worker pool, while FLEditor WASM uses the
cooperative single-thread scheduler. See
[`TASK_RUNTIME_MODEL.md`](../TASK_RUNTIME_MODEL.md) for the runtime model.

## Handles and states

A **task ID** identifies one execution. A **subscription ID** identifies a
long-lived event registration; every handler dispatched by that subscription
gets a separate task ID. These are runtime-local numeric handles and must not
be interchanged.

`task.state(taskId)` returns one of these numeric states:

| Numeric value | State | Meaning |
|---:|---|---|
| `1` | `CREATED` | Task record exists but has not started |
| `2` | `RUNNABLE` | Eligible for scheduler execution |
| `3` | `RUNNING` | Currently owns a scheduler execution turn |
| `4` | `WAITING` | Suspended on a task, timer, queue, event or synchronization dependency |
| `5` | `COMPLETED` | Finished successfully (`OK` or normal completion) |
| `6` | `FAILED` | Finished with `FAIL`, unhandled `PANIC` or runtime error |
| `7` | `CANCELLED` | Cancellation was committed and task-owned cleanup completed |

Terminal states are `COMPLETED`, `FAILED` and `CANCELLED`. Task IDs are not
reused during one runtime's lifetime. Completed task records remain available
for state/result inspection until runtime teardown.

## API summary

| Call | Returns | Behavior |
|---|---|---|
| `task.spawn(#block, ...)` | NUMBER — task ID | Creates and starts a child task at a named block, passing deep-copied positional arguments |
| `task.spawnUi(#block, ...)` | NUMBER — task ID | Creates the runtime's single dedicated UI-role task at a named block, passing deep-copied positional arguments |
| `task.wait(taskId)` | BOOL — `true` | Waits for a task to reach any terminal state; returns immediately if it already has |
| `task.sleep(milliseconds)` | BOOL — `true` | Suspends the current task until a monotonic timer expires; zero is a cooperative yield |
| `task.state(taskId)` | NUMBER — state enum | Reads the current lifecycle state of an existing task |
| `task.result(taskId)` | OBJECT | Reads terminal result fields: `state`, `exitCode`, `termination`, `diagnostic` |
| `task.spawnFor(sourceId, sourceKind, eventName, #handler, options?, ...)` | NUMBER — subscription ID | Registers an event handler; each event starts a task with the event value followed by bound arguments |
| `task.spawnForMode(sourceId, sourceKind, eventName, #handler, mode, ...)` | NUMBER — subscription ID | Compatibility form of `spawnFor` with `parallel` or `serial` dispatch |
| `task.spawnForLimit(sourceId, sourceKind, eventName, #handler, mode, maxActive, ...)` | NUMBER — subscription ID | Compatibility form with dispatch mode and a maximum number of active handlers |
| `task.stopFor(subscriptionId)` | BOOL — `true` | Immediately unregisters an idle subscription and discards its queued events; fails while dispatch/handlers are active |
| `task.cancelFor(subscriptionId)` | BOOL — `true` | Stops future dispatch, discards queued events and lets already-active handlers finish |
| `task.waitForStarted(sub, 'task.sub', count, timeoutMs?)` | BOOL | Waits until `count` handler tasks have started executing |
| `task.waitForCompleted(sub, 'task.sub', count, timeoutMs?)` | BOOL | Waits until `count` started handler tasks have reached terminal states |
| `task.waitForAll(sub, 'task.sub', timeoutMs?)` | BOOL | Waits for every delivery accepted before the call's watermark to settle |
| `task.waitForIdle(sub, 'task.sub', idleMs, timeoutMs?)` | BOOL | Waits until queued and active work is empty and stays idle for `idleMs` |
| `task.cancel(taskId)` | BOOL — `true` | Requests cooperative cancellation of one task; does not cancel siblings or its source subscription |
| `task.shutdown()` | BOOL — `true` | Requests graceful shutdown of the entire runtime and its event subscriptions |
| `task.createTopic()` | NUMBER — topic ID | Allocates an anonymous in-runtime application event source (`sourceKind` `task.topic`) |
| `task.createEvent(topicId, eventName)` | BOOL — `true` | Registers a named event on a topic; required before `spawnFor` or `emit` on that name |
| `task.emit(topicId, eventName, value)` | BOOL — `true` | Publishes one event to every matching `task.spawnFor()` subscription |
| `task.closeEvent(topicId, eventName)` | BOOL — `true` | Closes one registered event; graceful shutdown for that event’s subscriptions |
| `task.closeTopic(topicId)` | BOOL — `true` | Closes the topic and every event on it |

## Creating and coordinating tasks

### `task.spawn(#block, ...)`

Creates a child VM from the current program's bytecode, starts it at the named
block and returns its task ID. The block's declared parameter count must match
the supplied argument count exactly:

```flat
use native task

#main
  child = task.spawn(#worker, 21, 'hello')
  task.wait(child)
  OK

#worker(number, text)
  io.outln(number)
  io.outln(text)
  OK
```

Arguments are evaluated in the parent and deep-copied into the child's
independent VM storage. Scalars, strings, LISTs and OBJECTs (including nested
collections) can be transferred. A FILE handle cannot be transferred because
file handles belong to one VM's file table. Mutating a copied LIST or OBJECT in
the child does not mutate the parent's value.

A spawned child is independently scheduled. Finishing `#main` does not
implicitly cancel it. The parent may wait for it, request cancellation, or
continue doing other work.

### `task.spawnUi(#block, ...)`

Creates the runtime's one dedicated **UI Task** and returns its task ID. Its
block parameter and argument-copying rules are identical to `task.spawn()`:
the target block's declared parameter count must exactly match the supplied
arguments, and transferable values are deep-copied into the child VM.

Only one UI Task may be created during a runtime's lifetime. A second call is
rejected with `task.spawnUi.exists`, even if the first UI Task has already
finished. The UI Task is a logical scheduler role, not a promise that the FlatL
block permanently runs on one operating-system thread. Native UI backends are
responsible for marshalling platform operations to the thread/event loop
required by their WebView implementation; FLEditor/WASM uses the browser host
and its event loop.

The UI Task owns UIWeb setup and lifecycle: `uiweb.create()`,
`uiweb.start()` and `uiweb.wait(ui)` must be called from this task. Other tasks
may still interact with existing windows through `uiweb.html()`,
`uiweb.evaljs()`, `uiweb.close()` and `uiweb.stop()`. This allows ordinary
`task.spawnFor()` handlers to respond to popup events and request UI updates
without becoming additional UI Tasks.

```flat
use native task
use native uiweb

#main
  uiTask = task.spawnUi(#uiOwner)
  task.wait(uiTask)
  OK

#uiOwner
  window = uiweb.create()
  uiweb.html(window, '<h1>Hello from the UI Task</h1>')
  ui = uiweb.start()
  uiweb.wait(ui)
  OK
```

Use `task.spawn()` for all other child work. `task.spawnFor()` handlers are
ordinary tasks and do not consume the UI Task slot.

### `task.wait(taskId)`

Registers a scheduler dependency on the target task and suspends the caller
until the target becomes `COMPLETED`, `FAILED` or `CANCELLED`. It returns `true`
when the wait is accepted. If the target is already terminal, the call returns
immediately. It does not return the target's result; use `task.result()` after
it resumes.

```flat
child = task.spawn(#worker)
task.wait(child)
state = task.state(child)
```

Self-wait, an unknown task ID and a dependency that would create a wait cycle
are rejected. A task cannot call `task.wait()` while it owns an open Channel
transaction, because suspending while holding that transaction could block
other tasks indefinitely. Waiting does not destroy the target task record.

### `task.sleep(milliseconds)`

Suspends the current task until a scheduler-managed monotonic deadline. It
does not call an OS sleep function from the VM native handler and does not
create a thread. Other runnable tasks continue to execute.

- The argument must be a whole NUMBER from `0` through `604800000` ms (seven
days).
- `0` yields cooperatively for a scheduler turn.
- Timer expiry makes the task runnable again; the call returns `true`.
- A task cannot sleep while it owns an open Channel transaction.

```flat
#worker
  task.sleep(250)
  io.outln('quarter second elapsed')
  OK
```

### `task.state(taskId)`

Returns the numeric state from the state table above. It is useful for
non-blocking observation, but state can change immediately after the call.
Use `task.wait()` when execution must continue only after a target is terminal.

### `task.result(taskId)`

Returns an OBJECT only after the task reaches a terminal state. Its fields are:

| Field | Type | Meaning |
|---|---|---|
| `state` | NUMBER | Terminal task state (`5`, `6` or `7`) |
| `exitCode` | NUMBER | VM exit code |
| `termination` | NUMBER | `FlatTermination` value: `1` OK, `2` COMPLETE, `3` FAIL, `4` PANIC, `5` ERROR, `6` CANCELLED; `0` UNKNOWN |
| `diagnostic` | STRING | VM diagnostic text, truncated to at most 127 bytes for this inline result; empty when there is no diagnostic |

An unknown task ID or a task that is not terminal has no available result.

```flat
use native task
use native obj

#main
  child = task.spawn(#worker, 40)
  task.wait(child)
  task.result(child) -> result
  obj.get(result, 'exitCode') -> exitCode
  obj.get(result, 'termination') -> termination
  obj.get(result, 'diagnostic') -> diagnostic
  io.outln(exitCode)
  io.outln(termination)
  io.outln(diagnostic)
  OK

#worker(value)
  io.outln(value)
  OK
```

## Event subscriptions

### `task.spawnFor(sourceId, sourceKind, eventName, #handler, options?, ...)`

Registers a persistent handler for the event tuple `(sourceId, sourceKind,
eventName)` and returns a subscription ID. `sourceId` is a positive NUMBER;
`sourceKind` and `eventName` are non-empty STRINGs. Each dispatched event starts
an ordinary isolated task. The handler's first parameter receives the event
value; remaining parameters receive the registration-time bound arguments.
Those bound values are deep-copied when the subscription is created.

For DBLM resize lifecycle events, pass the DB handle as `sourceId` and
`'dblm'` as `sourceKind`. The native resolves that VM-local handle to the
process-local LMDB environment identity, allowing separate task VMs that open
the same environment to subscribe to the same `started`, `finished`, and `error`
events. Other source kinds retain their normal numeric source-ID behavior.

The handler block's parameter count must equal **one event parameter plus the
number of bound arguments**. For example:

```flat
use native task

#main
  options = {
    mode: 'serial',
    queueCapacity: 32,
    overflow: 'wait'
  }
  subscription = task.spawnFor(sourceId, 'socket', 'receive', #onData,
                               options, 'connection-A')
  OK

#onData(event, connectionName)
  io.outln(connectionName)
  -- Inspect the event using the event-source module's documented schema.
  OK
```

Built-in event sources include:

| `sourceKind` | `eventName` | Source |
|---|---|---|
| `task.topic` | names registered with `task.createEvent()` | Application-local bus in the active runtime; see [Application topics](#application-topics-tasktopic) below |
| `socket` | `open`, `receive`, `connection`, `close`, `error` | TCP/WebSocket socket and listener events; see [`sockets.md`](./sockets.md) for event payloads and applicability |
| `mq` | `message` | Message Queue delivery; event value is the standard OBJECT envelope `{ messageId, payload }`; see [`mq.md`](./mq.md) |

For `mq`, V1 permits one message subscription per queue so delivery ownership
and ACK/NACK attribution remain unambiguous. Other event tuples can be used by
host integrations that publish matching events through the runtime event
broker; merely registering an arbitrary tuple does not create an event source.

#### `spawnFor` options

The optional options OBJECT accepts only these keys:

| Key | Type / values | Meaning |
|---|---|---|
| `mode` | STRING: `parallel` or `serial` | Dispatch handlers concurrently or one at a time |
| `maxActive` | Positive whole NUMBER | Maximum active handlers in parallel mode; serial mode always permits one |
| `queueCapacity` | Positive whole NUMBER | Maximum queued events for this subscription; default `256` |
| `overflow` | STRING: `wait`, `dropOldest`, `dropNewest`, `error` | Policy when the event queue is full |

For `task.spawnFor()` the defaults are `parallel`, unlimited `maxActive`,
`queueCapacity = 256`, and `error` overflow. This applies both when the
options OBJECT is omitted and when it is present but omits `overflow`.
Consequently, a full subscription queue rejects a publication unless
`overflow: 'wait'` (or a drop policy) is selected explicitly.

The compatibility forms `task.spawnForMode()` and `task.spawnForLimit()` retain
their legacy `wait` overflow policy and the same default queue capacity of
`256`. This is an intentional compatibility difference: new `spawnFor()`
registrations default to `error`, while the legacy forms default to `wait`.

The options parser treats an OBJECT containing at least one recognized option
key as the options OBJECT; an ordinary bound OBJECT without any of those keys
remains a bound argument. Unknown keys in an options OBJECT are rejected.

- `wait`: the event producer receives backpressure when the subscription queue
  is full; publication does not silently drop an event.
- `dropOldest`: discard the oldest queued event to admit the new event.
- `dropNewest`: discard the new event when the queue is full.
- `error`: reject publication when the queue is full.

`serial` mode forces one active handler regardless of `maxActive`. In
`parallel` mode, `maxActive` limits the number of handler tasks running at the
same time; additional events remain queued according to the overflow policy.

### `task.spawnForMode(...)` and `task.spawnForLimit(...)`

These are compatibility forms retained for existing programs. Prefer the
options OBJECT on `task.spawnFor()` for new code.

- `task.spawnForMode(sourceId, sourceKind, eventName, #handler, mode, ...boundArgs)`
  selects `parallel` or `serial` mode.
- `task.spawnForLimit(sourceId, sourceKind, eventName, #handler, mode, maxActive, ...boundArgs)`
  also sets a positive maximum number of active handlers (relevant to parallel
  mode).

Both use the default event queue capacity and wait-on-overflow behavior.

### `task.stopFor(subscriptionId)`

Immediately unregisters the subscription and discards queued events. It is
intended for an idle subscription: the operation is rejected if a handler is
active or the subscription is currently dispatching. It does not cancel
handler tasks.

### `task.cancelFor(subscriptionId)`

Requests graceful cancellation of a subscription. No new events are accepted,
queued-but-undispatched events are discarded, and handlers already dispatched
are allowed to finish normally. The runtime reclaims the subscription after
the final active handler and any in-progress dispatch have drained.

Use `stopFor` when the subscription is idle and can be removed immediately;
use `cancelFor` when active handlers must be allowed to complete.

### Waiting for subscription work

The four `waitFor*` calls coordinate work created by one persistent `spawnFor`
subscription. Pass the subscription ID and the explicit resource type `'task.sub'`.
They return `true` when the requested condition is met and `false` when an
optional timeout expires. Timeouts are milliseconds; omitting `timeoutMs`
means there is no maximum wait. A timeout value of zero is also treated as no
maximum wait. A timeout does not cancel the subscription, handlers, or queued
events.

- `task.waitForStarted(sub, 'task.sub', count, timeoutMs?)` uses a cumulative
  per-subscription counter. A handler counts only when the scheduler begins
  executing it; a handler merely queued or created does not count.
- `task.waitForCompleted(sub, 'task.sub', count, timeoutMs?)` uses a cumulative
  counter of started handlers that reached a terminal state. Normal completion,
  failure, and cancellation all count as terminal completion.
- `task.waitForAll(sub, 'task.sub', timeoutMs?)` captures a watermark on its
  first invocation and waits until all deliveries accepted up to that sequence
  have either completed or been discarded. Events published after the call do
  not extend this wait. Parallel handlers may finish out of order; the runtime
  does not release the waiter until the entire prefix is settled.
- `task.waitForIdle(sub, 'task.sub', idleMs, timeoutMs?)` includes both queued
  events and active handlers. It succeeds only when no dispatch is in progress,
  the queue is empty, no handler is active, and that state has remained true for
  `idleMs`. New activity restarts the quiet interval. `timeoutMs`, when supplied,
  is a separate maximum total wait.

All waits are cooperative scheduler waits, not OS-thread blocking or polling.
They are cumulative for one subscription, which remains subscribed after a
successful wait. A handler cannot wait on its own subscription with any `waitFor*` call;
such calls are rejected to avoid self-dependency or deadlock.

Example — publish a batch, wait for its handlers, then wait for a quiet window:

```flat
use native task

#main
  topic = task.createTopic()
  task.createEvent(topic, 'command')
  sub = task.spawnFor(topic, 'task.topic', 'command', #onCommand)
  for i = 1 to 100
    task.emit(topic, 'command', i)
  next
  task.waitForAll(sub, 'task.sub', 5000)
  task.waitForIdle(sub, 'task.sub', 1000, 10000)
  task.cancelFor(sub)
  OK

#onCommand(value)
  process(value)
  OK
```

## Application topics (`task.topic`)

Application topics are an **in-runtime event bus** for your own logic. They
reuse the same `task.spawnFor()` broker as sockets and MQ, but identify
sources with a numeric **topic ID** and the fixed `sourceKind` **`'task.topic'`**.
Host tuples such as `(socketId, 'socket', 'open')` never collide with
`(topicId, 'task.topic', 'open')`, so event names like `open` or `message`
are allowed on a topic.

A topic has **no display name** — only the numeric ID returned by
`task.createTopic()`. Each event name must be registered with
`task.createEvent()` before any `task.spawnFor()` or `task.emit()` on that
`(topicId, eventName)` pair.

Typical flow:

```flat
use native task
use native channel

#main
  topicId = task.createTopic()
  task.createEvent(topicId, 'order.placed')
  shared = channel.create()
  task.spawnFor(topicId, 'task.topic', 'order.placed', #onOrder, shared)
  task.emit(topicId, 'order.placed', { id: 42, total: 19.5 })
  task.sleep(1)
  stored = channel.var(shared, 'lastId')
  io.outln(stored)
  channel.destroy(shared)
  OK

#onOrder(payload, shared)
  channel.set(shared, 'lastId', payload.id)
  OK
```

Handlers may use `channel`, `sync`, and other runtime modules the same way as
MQ or socket handlers. When updating numeric channel fields, use
`math.calc('expr') -> var` (FlatL does not allow `var = a + b` on its own). For
example, a serial handler that counts deliveries:

```flat
use native math

#onTick(payload, shared, mutexId)
  sync.mxLock(mutexId)
  count = channel.var(shared, 'count')
  math.calc('count + 1') -> nextCount
  channel.set(shared, 'count', nextCount)
  sync.mxUnlock(mutexId)
  OK
```

Use `task.cancelFor()` / `task.closeEvent()` / `task.closeTopic()` for the same
graceful shutdown semantics as host event sources. Topic registration,
subscription admission, event publication, and close transitions are serialized
by the runtime scheduler lock. If `spawnFor()` or `emit()` races with a close,
it takes effect before the close boundary or is rejected after it; it cannot
register a new listener or enqueue a new event after the event/topic is closed.
Queued events are discarded at close, while handler tasks already dispatched
are allowed to finish.

Resource introspection: `mem.infoResId(topicId, 'task.topic')` returns
`live`, `closed`, or `unknown` (see [`mem.md`](./mem.md)).

### `task.createTopic()`

Creates one topic source and returns its topic ID. Up to **8192** topics may be
created per runtime lifetime (including topics already closed; IDs are not
reused).

```flat
use native task

#main
  topicId = task.createTopic()
  io.outln(topicId)
  OK
```

### `task.createEvent(topicId, eventName)`

Registers `eventName` on `topicId`. Names are **1–32 ASCII characters**, must
start with an ASCII letter (`A–Z` or `a–z`), and may contain ASCII letters,
digits, `.`, `_`, and `-`.

```flat
use native task

#main
  topicId = task.createTopic()
  task.createEvent(topicId, 'item.ready')
  task.createEvent(topicId, 'batch.done')
  OK
```

Duplicate `(topicId, eventName)` pairs are rejected. Invalid names are
rejected.

### `task.emit(topicId, eventName, value)`

Publishes `value` to every active `task.spawnFor(topicId, 'task.topic',
eventName, …)` subscription. The value is deep-copied; FILE handles cannot be
transferred.

At least **one** matching subscription must exist at emit time; emitting
without a subscriber is a program error. With the default `overflow: 'error'`
on the subscription, a full per-subscription queue rejects the publish. With
`overflow: 'wait'`, the emitting task cooperatively yields until space is
available (same backpressure contract as MQ/socket producers).

```flat
use native task

#main
  topicId = task.createTopic()
  task.createEvent(topicId, 'ping')
  task.spawnFor(topicId, 'task.topic', 'ping', #onPing, 'worker-1')
  task.emit(topicId, 'ping', { text: 'hello' })
  OK

#onPing(payload, workerName)
  io.outln(workerName)
  io.outln(payload.text)
  OK
```

### `task.closeEvent(topicId, eventName)` and `task.closeTopic(topicId)`

Gracefully close one event or the entire topic. Further `emit` calls on
affected events are rejected. Queued-but-undispatched events are discarded;
handler tasks already running are allowed to finish (same spirit as
`task.cancelFor()`). `closeTopic` closes **all** events on the topic, including
events not closed individually.

```flat
use native task

#main
  topicId = task.createTopic()
  task.createEvent(topicId, 'work')
  task.spawnFor(topicId, 'task.topic', 'work', #onWork)
  task.emit(topicId, 'work', 1)
  task.closeTopic(topicId)
  io.outln('closed')
  OK

#onWork(payload)
  task.sleep(10)
  io.outln('handler-done')
  OK
```

Topic-specific diagnostics include `task.topic.unknown`,
`task.event.unknown`, `task.event.exists`, `task.createEvent.name`,
`task.topic.closed`, `task.event.closed`, `task.emit.no-subscriber`,
`task.emit.overflow`, and `task.createTopic.limit`.

## Cancellation and shutdown

### `task.cancel(taskId)`

Requests cooperative cancellation of one task and returns `true` when the
request is accepted. Repeated requests are idempotent; requesting cancellation
of an already-terminal task is also accepted as a no-op. The scheduler commits
cancellation at a safe point and performs task-owned cleanup before publishing
`CANCELLED` and waking dependants.

Cancellation cannot preempt a synchronous native call that does not yield. A
long-running native call therefore delays observation of the request. If the
task completes or fails before the scheduler observes the request, that
terminal outcome wins. Cancellation does not execute user-level `finally` or
`defer` blocks. It does not cancel sibling tasks or automatically unregister
the event subscription that may have created the task.

### `task.shutdown()`

Requests graceful runtime shutdown (DRAIN). New task work is no longer
admitted, event subscriptions are cancelled and their queued events are
discarded, while already-started tasks and handlers are allowed to finish.
Unresolved waits can therefore keep DRAIN blocked; this is intentional for a
programmatic request to finish accepted work naturally.

FLEditor's **Stop** button has a different intent: it stops the entire program.
It closes UIWeb windows, then requests runtime-wide cooperative cancellation
(CANCEL), which schedules cleanup for every nonterminal task, including tasks
waiting on `task.wait`, MQ, synchronization primitives, timers or event work.
The scheduler owns VM teardown and task-owned resource cleanup; it does not
asynchronously kill a running native C call and does not execute user-level
`finally`/`defer` blocks. A native call that does not return to a scheduler safe
point can delay completion. Force Stop remains an escalation control for a
shutdown that cannot make progress. Completion of `#main` does not implicitly
call `task.shutdown()`.

## Runnable examples

The repository includes these examples under
[`examples/task_lifecycle/`](../../examples/task_lifecycle/):

- `cancel_task.fl` — request cancellation of one task.
- `cancel_subscription.fl` — stop future event-handler dispatch while active
  handlers may finish.
- `graceful_shutdown.fl` — request runtime-wide DRAIN.
- `observe_result.fl` — wait for a child and inspect its terminal result.

Socket and MQ subscription examples are also available in
[`examples/`](../../examples/), including `raw_tcp_server_echo.fl`,
`websocket_server_multi_client.fl`, `websocket_client_request_ack.fl`, and
`mq_dead_letter.fl`.

## Diagnostics

Native failures use `task.*` panic details. Common reasons include
`task.spawn.args`, `task.spawn.value`, `task.spawn.failed`,
`task.spawnUi.context`, `task.spawnUi.args`, `task.spawnUi.value`,
`task.spawnUi.failed`, `task.spawnUi.exists`,
`task.wait.id`,
`task.wait.invalid`, `task.sleep.args`, `task.sleep.range`,
`task.state.invalid`, `task.result.unavailable`, `task.spawnFor.args`,
`task.spawnFor.source`, `task.spawnFor.handler`, `task.spawnFor.options`,
`task.stopFor.invalid`, `task.cancelFor.invalid`, `task.cancel.invalid`,
`task.shutdown.failed`, `task.createTopic.context`, `task.createTopic.failed`,
`task.createTopic.limit`, `task.createEvent.context`, `task.createEvent.args`,
`task.createEvent.name`, `task.event.exists`, `task.event.unknown`,
`task.topic.unknown`, `task.topic.closed`, `task.event.closed`,
`task.emit.context`, `task.emit.args`, `task.emit.no-subscriber`,
`task.emit.overflow`, `task.closeEvent.context`, `task.closeEvent.args`,
`task.closeTopic.args`, and `task.topic.failed`. A line modifier (`?` or `~`) can handle recoverable
native failures according to the normal FlatL panic rules; see
[`SPECIFICATION.md`](../SPECIFICATION.md) §1.2.2.
