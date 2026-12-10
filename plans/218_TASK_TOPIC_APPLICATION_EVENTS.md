# Task topic application events (`task.topic`)

**Status:** implemented — initial implementation delivered in stage793; concurrency and lifecycle hardening delivered in stage794.  
**Related:** [66 — Event-driven Task Dispatch and Host Event Sources](66_EVENT_DRIVEN_TASKS_AND_EVENT_SOURCES.md) (generic broker + `task.spawnFor()`).  
**Module:** `task` only (no separate `event` module).

## 1. Goal

Give FlatL programs a **first-class in-runtime event bus** for application logic: define named events under an anonymous **topic**, subscribe with the existing **`task.spawnFor()`** contract, and **emit** payloads from any task without sockets, MQ, or UIWeb.

Host/I/O sources (`socket`, `mq`, `uiweb`) keep publishing through their adapters. Application topics use a dedicated `sourceKind` so tuples never collide with system sources.

## 2. Broker mapping

The runtime broker already matches **`(sourceId, sourceKind, eventName)`**.

| Role | Value |
|------|--------|
| `sourceId` | **`topicId`** — positive NUMBER from `task.createTopic()` |
| `sourceKind` | **`'task.topic'`** — fixed protocol constant (not user-chosen) |
| `eventName` | User string registered with `task.createEvent()` |

Publication:

```c
flat_runtime_event_publish(runtime, topicId, "task.topic", eventName, payload, ...);
```

Subscription (unchanged public shape):

```flat
subId = task.spawnFor(topicId, 'task.topic', eventName, #handler, options?, ...boundArgs)
```

**No reserved event names** for `task.topic`: `open`, `receive`, `message`, etc. are valid on a topic because `(topicId, 'task.topic', 'open')` ≠ `(socketId, 'socket', 'open')`.

## 3. Public API (v1)

All calls require an active **FlatRuntime** task scheduler (same as existing `task.*`).

| Call | Returns | Behavior |
|------|---------|----------|
| `task.createTopic()` | NUMBER `topicId` | Allocates one topic source. **No display name** — identity is only the numeric id. |
| `task.createEvent(topicId, eventName)` | BOOL `true` | Registers `eventName` on `topicId`. Duplicate `(topicId, eventName)` → error. |
| `task.emit(topicId, eventName, value)` | BOOL `true` | Publishes `value` if the event exists and is not closed. Deep-copies `value`; FILE handles rejected. |
| `task.closeEvent(topicId, eventName)` | BOOL `true` | Closes one event: no further `emit`; subscription cleanup per §6. |
| `task.closeTopic(topicId)` | BOOL `true` | Closes topic and **all** its events (including events not closed individually). |

Subscription and dispatch reuse existing APIs:

- `task.spawnFor(topicId, 'task.topic', eventName, #handler, options?, ...)`
- `task.stopFor(subscriptionId)` / `task.cancelFor(subscriptionId)`

### Example

```flat
use native task

#main
  topicId = task.createTopic()
  task.createEvent(topicId, 'order.ceva')
  task.createEvent(topicId, 'aa1192')

  task.spawnFor(topicId, 'task.topic', 'order.ceva', #onOrder, { mode: 'serial' })

  task.emit(topicId, 'order.ceva', { id: 42 })
  task.emit(topicId, 'aa1192', { ping: 1 })

  task.closeEvent(topicId, 'aa1192')
  task.closeTopic(topicId)
  OK

#onOrder(payload)
  io.outln(payload.id)
  OK
```

### 3.1 Runtime scope and callers

- **`createTopic`**, **`createEvent`**, **`emit`**, **`closeEvent`**, and **`closeTopic`** are allowed from **any task** in the active runtime: `#main`, `task.spawn` children, `task.spawnFor` handlers, UI task, etc. There is no “creator-only” ownership.
- They require the same **FlatRuntime task scheduler** bridge as existing `task.*` APIs. One-shot VM runs without `--runtime` / scheduled `flatl crun` cannot call them.
- **`topicId`** is owned by the **`FlatRuntime` instance**, not by the creating task. It may be passed to other tasks via `task.spawn` arguments, bound `spawnFor` arguments, or other transfer rules that deep-copy NUMBER values (same pattern as `mq.create` queue IDs).
- A **`topicId` is valid only in the runtime that created it**. It must not be used across two independent runtime lifetimes in the same process.

### 3.2 Concurrency and thread ownership

- Topic registry updates and **`task.emit`** must run through natives invoked while a **worker is executing FlatL bytecode** for that runtime (as with `mq.send` and `task.spawn`). They are **not** published from arbitrary foreign threads without holding the runtime contract.
- **`flat_runtime_event_publish()`** already serializes broker work under **`scheduler_mutex`**. The topic table (create/close/register event names) must use the **same lock** (or an equivalent runtime lock nested consistently) so parallel workers cannot corrupt registry state.
- **Native worker pool:** multiple pthread workers may call `emit` on the same `topicId` concurrently; correctness relies on mutex-protected registry + publish, then handler dispatch via the scheduler (same model as concurrent socket event delivery).
- **WASM / cooperative single-thread:** no extra threading rules beyond existing runtime semantics.
- Unlike socket/uiweb adapters, there is **no** separate I/O thread publishing `task.topic` events without a FlatL caller; this keeps `emit` tied to `FlatRuntime*` from the task bridge.
- **Implementation constraints:** do not reuse **`topicId`** values during one runtime lifetime after `closeTopic`; reject `emit` when `lifecycle != RUNNING` (no `task.topic` equivalent to socket terminal `close` publish unless explicitly added later); avoid holding `scheduler_mutex` across nested native entry that can re-enter the runtime (same discipline as MQ and existing event paths).

## 4. Event name validation

| Rule | |
|------|--|
| Length | 1–32 characters (entire string) |
| First character | ASCII letter `A–Z` or `a–z` |
| Remaining characters | Letters, digits, `.`, `_`, `-` |
| Dots | No restriction on consecutive dots (`a.....b` allowed) |
| Reserved names | **None** (isolation via `sourceKind`) |

Invalid names → `task.createEvent.name` (or shared `task.topic.name`).

Unknown topic → `task.topic.unknown`. Unknown / uncreated event → `task.event.unknown`. Closed topic/event → `task.topic.closed` / `task.event.closed` (implemented).

## 5. Topic lifecycle

```
createTopic() → topic LIVE
  createEvent(topic, name) → event LIVE on topic
  emit / spawnFor → allowed while topic + event LIVE
  closeEvent(topic, name) → event CLOSED
  closeTopic(topic) → topic CLOSED, all events CLOSED
```

- `createEvent` after `closeTopic` → error.
- `emit` on closed event or topic → error.
- `spawnFor` on unregistered `eventName` → error (events must be created explicitly before subscribe).

**Topic has no name string** — programs only pass `topicId`. Closing by id is sufficient; no `closeTopic('order')`.

## 6. Subscriptions on close

**Graceful shutdown** (see §11): **`closeEvent` / `closeTopic`** stop new `emit`, discard queued events on affected subscriptions, and **let active handler tasks finish** (`cancelFor`-style). `stopFor` remains for explicit idle unsubscribe.

## 7. Dispatch and queue behavior

Reuse broker defaults for `task.spawnFor()`:

- Options OBJECT: `mode`, `maxActive`, `queueCapacity`, `overflow`.
- Defaults: `parallel`, unbounded `maxActive`, `queueCapacity = 256`, `overflow = 'error'`.
- With **`overflow: 'wait'`** on a subscriber, a full per-subscription queue makes publish return `-2`; **`task.emit`** cooperatively waits/yields and retries (see §11). With default **`error`**, full queue → emit failure / **`task.emit.overflow`**.
- **`task.emit.no-subscriber`** when no matching `spawnFor` exists (§11).

Multiple `spawnFor` registrations on the same `(topicId, 'task.topic', eventName)` are allowed (fan-out), unlike MQ v1 (one `message` subscription per queue).

## 8. Implementation architecture

1. **`FlatRuntime` state:** table of topics (id, closed, list of event records: name, closed).
2. **`mod_task.c`:** natives `createTopic`, `createEvent`, `emit`, `closeEvent`, `closeTopic`; validate names; bridge to `flat_runtime_event_publish`.
3. **IDs:** allocate `topicId` from a runtime-local counter (same style as queue/socket ids); do not reuse ids during runtime lifetime.
4. **`emit`:** resolve topic + registered event → build `FlatValue` from VM arg → publish.
5. **Teardown:** `closeTopic` on runtime shutdown walks all topics (or integrate into existing shutdown path).
6. **WASM / native:** same code path; no pthread publish from FlatL user code (emit runs on calling task, publish under scheduler lock as today).

**`mem.infoResId(topicId, 'task.topic')`** (v1): returns `live`, `closed`, or `unknown` for a topic handle (same hint style as `http` / file resources).

## 9. Non-goals (v1)

- No user-visible topic name / registry by string.
- No persistence across runtime restarts.
- Not a replacement for **MQ** (ACK, DLQ, retry, single-consumer delivery).
- No `select`/multiplex API; use multiple `spawnFor` handlers or explicit application routing.
- No change to `spawnFor` arity (still NUMBER `sourceId`).

## 10. Documentation and tests

- Extend **`doc_src/natives/task.md`**: section “Application topics (`task.topic`)”, table entry for `sourceKind` `task.topic`.
- Cross-link from **`plans/66_...`** §7 as the application-local adapter.
- **`mem.infoResId`** and FLEditor topic visibility per §11 observability.
- Tests under **`test/cases/task/`** (and optional `flvm` broker regressions):
  - create → subscribe → emit → handler runs with payload + bound args
  - duplicate `createEvent` rejected
  - name validation (length, first char, charset)
  - `closeEvent` / `closeTopic` suppress emit
  - fan-out: two subscriptions, one emit delivers two tasks
  - serial vs parallel options
  - overflow `error` / `wait` with bounded queue

## 11. Agreed decisions (implemented contract)

### Registration and panics

- **`createEvent` is mandatory** before `spawnFor` or `emit` on that `(topicId, eventName)`.
- Unknown **topic** id → **`task.topic.unknown`**.
- Unknown / never-created **event** on a valid topic → **`task.event.unknown`**.
- The same rules apply to **`spawnFor`** and **`emit`**.

### `emit` requires at least one subscriber

- **`task.emit`** fails with **`task.emit.no-subscriber`** when there is **no** active `spawnFor` registration for that exact `(topicId, 'task.topic', eventName)` at emit time (0 matching subscriptions). This is **stricter** than the generic broker default (publish with 0 listeners is otherwise a silent success).
- Rationale: application events are intentional signals; emitting without a listener is a program error.

### Graceful close

- **`closeEvent`** and **`closeTopic`** perform **graceful shutdown**: no further `emit`; discard queued events for affected subscriptions; **let already-running handler tasks finish** (same spirit as **`task.cancelFor`** — stop new dispatch, do not hard-cancel active handlers unless runtime teardown escalates).
- **`closeTopic`** closes the topic and **all** events on it, including events not individually passed through **`closeEvent`**.

### Queue, overflow, and `emit`

Subscription queues are **per `spawnFor` registration**, not per topic.

| Concept | Meaning |
|---------|---------|
| **`queueCapacity`** | **Upper bound** on how many events one subscription may buffer while waiting for handler tasks (default **256** on `task.spawnFor()` — see `doc_src/natives/task.md`). This is **not** a upfront reservation: queued events use **dynamic allocation** per node (same as existing broker queues); memory grows with actual backlog until the cap. |
| **Full queue** | That subscription already has **`queueCapacity`** events queued and not yet consumed by dispatch — no further admits until dispatch drains or overflow policy applies. |
| **`overflow: 'error'`** (default on `spawnFor`) | If the queue is full, **`flat_runtime_event_publish`** rejects the publish (**`-3`**); **`task.emit`** should surface failure (panic **`task.emit.overflow`** or BOOL `false` — pick one at impl; prefer **panic** to match no-subscriber policy). |
| **`overflow: 'wait'`** | If the queue is full, publish returns **`-2`** (backpressure). The **emitting task** must not block an OS thread: native registers cooperative wait/yield and **retries** `emit` when the subscription has space (same broker contract as socket adapters). |

For **`overflow: 'dropOldest'` / `dropNewest`**, behavior stays the existing broker semantics on that subscription.

### Allocation limits

- **Dynamic allocation** everywhere: topic registry, per-topic event name tables, broker queue nodes, and subscription backlogs — **no** pre-sized pools of 256 (or 8192) slots at `spawnFor` / `createTopic` time.
- **Hard cap (v1):** at most **8192** **`task.createTopic()`** allocations per **runtime lifetime** (counter includes topics still live or already closed — **no id reuse**, so the cap is on total topics ever created in that run). **`createEvent`** per topic: **no separate cap** beyond available memory; duplicate names still rejected.
- If the cap is hit → **`task.createTopic.limit`**.

### Observability (v1)

- **`mem.infoResId(topicId, 'task.topic')`** — see §8; document in `doc_src/natives/mem.md` and `task.md`.
- **FLEditor / WASM monitoring:** extend runtime telemetry so the existing **Tasks / Subscriptions** monitoring surface includes **`task.topic`** data alongside socket/MQ/uiweb subscriptions:
  - per-topic: `topicId`, lifecycle (`live` / `closed`), count of registered event names;
  - per registered event: `eventName`, open/closed;
  - existing subscription JSON should already expose `sourceKind` / `eventName` / `sourceId` — verify `task.topic` tuples appear and add a **Topics** subsection or filter when the panel lists subscriptions (see `flat_wasm_subscription_stats_json`, plan 135 / FLEditor Monitoring panel).
- Native **flvm --runtime** introspection hooks (if any) should list topic registry consistently with WASM.

Deliver docs + at least one smoke check that FLEditor can read topic/subscription telemetry after emit/spawnFor (manual or `test/fleditor/*_smoke.mjs` if low-cost).

## 12. Former open items (closed)

- Panic key prefix: **`task.topic.*`**, **`task.event.*`**, **`task.emit.*`** as above.
- `createEvent` required before both **`spawnFor`** and **`emit`**: **yes**.

---

**Summary:** Anonymous **`topicId`**, many **`eventName`** strings per topic, fixed kind **`'task.topic'`**, **`task.emit`** + existing **`task.spawnFor`** — application events without reserved names, isolated from `socket` / `mq` / `uiweb` by the broker tuple.

## 13. Implementation and hardening record

The v1 API and broker integration are implemented. The public API remains unchanged:
`task.createTopic()`, `task.createEvent()`, `task.emit()`, `task.closeEvent()`,
`task.closeTopic()`, and the existing `task.spawnFor()` subscription contract.

Stage794 hardening:

- Topic/Event validation and handler-subscription insertion now share the runtime
  scheduler mutex. A `spawnFor` racing with `closeEvent`/`closeTopic` is therefore
  either registered before close and cancelled by it, or rejected after close.
- Topic validation and broker fan-out now occur in the same scheduler-mutex
  critical section. An `emit` racing with close is either published before the
  close transition or rejected after it; it cannot publish into a closed event.
- `closeEvent` and `closeTopic` mark matching broker subscriptions cancelled
  while still holding the same mutex used to mark the Topic/Event closed. The
  scheduler reaper discards queued events and retains already-dispatched handler
  tasks until they finish.
- Event-name validation is explicitly ASCII and locale-independent.
- Topic creation and event registration reject admission after runtime shutdown
  has started.

Additional regression coverage includes emit-after-close, spawn-after-close,
non-ASCII event names, graceful close of one Event, and native concurrent races
between subscribe/emit and close. The native race test performs 64 subscribe/close
races and 64 emit/close races per run.
