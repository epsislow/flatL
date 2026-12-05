# 151 — In-Process Task Message Queues: Approved V1 Design

## Status

**V1 design approved by the user — implementation through Archive 639 includes bounded storage, runtime registry, native send/receive, ACK/NACK, task ownership, terminal NO_REPLY transition and blocking scheduler waits using the existing Channel retry/yield mechanism. Archive 640 adds MQ resource vertices to the existing typed runtime wait graph and rejects real cross-queue deadlock cycles. Wait Graph is shared runtime infrastructure, not an MQ-specific graph implementation.** Archive 641 completes task-held queue handle ownership and close-busy checks. Archive 642 adds deterministic blocked-sender/blocked-receiver cancellation recovery and bounded-capacity competing-producer regression coverage; the test runs once cooperatively and eight fresh native worker-pool runtimes.

The goal is RabbitMQ-inspired producer/consumer messaging inside one
`FlatRuntime`, not an AMQP implementation or a network broker.

## 1. Keep the concepts separate

There are already three queue-like mechanisms in FlatL, and this subsystem
must not conflate them:

1. **Scheduler ready queue** — internal task-ID dispatch queue; not
   application-visible.
2. **`task.spawnFor()` event queues** — bounded per-subscription host-event
   queues whose existing overflow policies remain unchanged.
3. **`mq` message queues** — application-visible runtime resources through
   which independent FlatL tasks publish and consume arbitrary values.

The subsystem is a separate native module named `mq`; it does not extend
`channel`, `task`, or the scheduler queue.

## 2. Goals and non-goals

### Goals

- Multiple producers and competing consumers share a FIFO queue.
- Runtime-local opaque numeric handles and unique message IDs.
- Payloads cross VM boundaries through owned deep copies; no VM pool pointers
  are retained by queue storage.
- Bounded capacity and explicit backpressure.
- Blocking operations suspend FlatL tasks through the scheduler, never native
  worker threads.
- Cooperative scheduling, native worker-pool scheduling and cooperative WASM
  have the same observable contract.
- Explicit delivery acknowledgement, no-reply visibility and manual
  recovery; no silent loss and no automatic infinite retry loop.
- Queue inspection and administrative operations do not accidentally consume
  messages.

### Non-goals for V1

- Network access, AMQP/RabbitMQ wire compatibility, persistence or
  cross-process communication.
- Exchanges, routing keys, topics, fan-out, priorities, delayed delivery,
  automatic retry policies or dead-letter queues.
- Durable storage, replication, clustering or a management UI.
- Replacing `task.spawnFor()` or Channel transactions.
- Arbitrary shared mutable payloads; messages are copied.

## 3. Approved V1 public API

```flat
use native mq

queue = mq.create(128)
mq.send(queue, { type: 'order.created', orderId: 101 })
delivery = mq.receive(queue)
mq.ack(queue, delivery.id)

readyCount = mq.count(queue)
snapshot = mq.get(queue, 10)           # non-destructive copies
noReply = mq.getNRs(queue, 20) # metadata, including messageId
payload = mq.getById(queue, messageId)
mq.requeue(queue, messageId)
mq.discard(queue, messageId)

mq.sendLock(queue)
# producers are temporarily prevented from sending
mq.sendUnlock(queue)

state = mq.state(queue)
mq.close(queue) # releases the queue resource; not a graceful pause
```

| Call | Approved behavior |
|---|---|
| `mq.create(capacity)` | Create an empty bounded FIFO queue; capacity is a positive whole number. |
| `mq.send(queue, payload)` | Deep-copy and enqueue. If full, suspend the task and retry when capacity becomes available. Reject while send-locked. |
| `mq.trySend(queue, payload)` | Immediate enqueue or `false` when full or send-locked; never waits. |
| `mq.receive(queue)` | Move the oldest READY message into the current task's IN_FLIGHT set; wait if no READY message exists. |
| `mq.tryReceive(queue)` | Immediate delivery or explicit empty result; never waits. |
| `mq.ack(queue, deliveryId)` | Permanently delete the owned delivery and release capacity. |
| `mq.nack(queue, deliveryId, requeue)` | If true, return the same message to READY; if false, permanently discard it. |
| `mq.count(queue)` | Return READY count only. |
| `mq.get(queue, count)` | Return copies of up to N READY messages in FIFO order. Non-destructive; includes `messageId`. |
| `mq.drop(queue)` | Delete all READY and NO_REPLY messages; preserve IN_FLIGHT deliveries. Return the number deleted. |
| `mq.state(queue)` | Return read-only queue state, counts, waiters and statistics. |
| `mq.getNRs(queue, count)` | Return copies of metadata for up to N NO_REPLY messages, including IDs, reason, attempts and consumer task ID; non-destructive. |
| `mq.getById(queue, messageId)` | Return an owned copy of the payload for a READY, DELAYED or NO_REPLY message addressed by ID; never changes queue state. IN_FLIGHT access is not exposed through this administrative method in V1. |
| `mq.requeue(queue, messageId)` | Move one NO_REPLY message back to READY, preserving its message ID and payload. |
| `mq.discard(queue, messageId)` | Permanently delete one NO_REPLY message and release capacity. |
| `mq.sendLock(queue)` | Temporarily prevent new sends. Existing READY and IN_FLIGHT messages are unaffected. |
| `mq.sendUnlock(queue)` | Re-enable sends after a send lock. |
| `mq.close(queue)` | Release and invalidate the queue resource, following FlatL's resource `close()` convention. It is not a pause, reopen, drain, or message-discard operation. |

`mq.destroy()` is **not** part of the API: `mq.close()` is the resource
release operation. There is no separate graceful-close/destroy pair.

## 4. Message lifecycle, acknowledgement and no-reply transition

Each message has a stable `messageId` unique within the lifetime of its queue.
IDs are not reused while that queue exists. The same ID is preserved when a
message is requeued after NACK or recovered from NO_REPLY.

The states are:

- **READY** — accepted and waiting for a consumer.
- **IN_FLIGHT** — delivered to one consumer task and awaiting settlement.
- **NO_REPLY** — its consumer task terminated without ACK or NACK; the message
  is retained for inspection and explicit recovery/discard. This status does
  not mean the payload is invalid; it records the absence of a consumer reply.

A successful `receive()` returns an owned delivery envelope:

```flat
{
  id: 501,
  payload: { type: 'order.created', orderId: 101 },
  redelivered: false,
  attempts: 1
}
```

The receiving VM owns its payload copy. The queue retains its own payload
until the message is ACKed, NACKed without requeue, dropped, discarded or
otherwise explicitly removed.

### ACK and NACK

- `ack` permanently removes the message from queue storage, frees its memory
  and releases one capacity slot. The consumer's own VM copy remains valid
  under normal VM ownership rules.
- `nack(..., true)` returns the same message to READY (at the FIFO head),
  marks it redelivered and leaves capacity occupied. Delivery attempt count is
  advanced on the next receive.
- `nack(..., false)` deletes the message and releases capacity.
- Only the task that owns an IN_FLIGHT delivery may ACK/NACK it. Duplicate,
  stale and non-owner settlement are deterministic errors.

### No ACK and no NACK at task termination

If a task completes with `OK`, terminates with `FAIL`, raises `PANIC`, or is
cancelled while it still owns an IN_FLIGHT delivery, each unsettled delivery
moves to **NO_REPLY**. It is **not automatically requeued and not deleted**.
This deliberately avoids both silent message loss and an unbounded retry loop
when the same handler deterministically fails every time.

NO_REPLY messages:

- remain owned by the queue and continue consuming capacity;
- are not delivered to normal consumers;
- are visible through `mq.getNRs(queue, count)`;
- expose `messageId`, reason (`OK`, `FAIL`, `PANIC`, `CANCEL`), attempts and
  consumer task ID;
- can be inspected with `mq.getById(queue, messageId)`;
- can be manually recovered with `mq.requeue()` or permanently removed with
  `mq.discard()` / `mq.drop()`.

No implicit ACK is inferred from `OK`. The application must explicitly ACK
successful processing.

## 5. Capacity, inspection and administrative behavior

Configured capacity counts **READY + IN_FLIGHT + DELAYED + NO_REPLY**. Every accepted
message occupies one slot until ACK, NACK without requeue, drop, discard, or
another explicit deletion. DELAYED retries retain capacity until they become READY
or reach an explicit terminal/administrative transition. This bounds both queued work and unacknowledged or
no-reply payload memory.

- `mq.count()` counts READY only, i.e. messages currently available to normal
  consumers.
- `mq.state()` reports `ready`, `inFlight`, `delayed`, `noReply`, `total`, `available`,
  sender/receiver waiters, send-lock status and cumulative statistics.
- `total = ready + inFlight + delayed + no-reply`.
- `available = capacity - total`.
- `mq.get()` copies up to N READY messages in FIFO order and includes each
  `messageId`. It does not reserve, consume, reorder or otherwise mutate them.
  Multiple callers may observe the same messages.
- `mq.getNRs()` similarly copies metadata only (not payloads), avoiding
  unnecessary copying of potentially large payloads.
- `mq.getById()` returns an independent payload copy for a READY or
  NO_REPLY ID; it does not change delivery state.
- `mq.drop()` removes all READY and NO_REPLY messages but never touches
  IN_FLIGHT deliveries. It returns the number removed and frees those slots.
- `mq.requeue()` preserves the original message ID and payload. It changes
  NO_REPLY to READY; the next delivery increments attempts and reports
  `redelivered = true`.
- `mq.discard()` removes only the addressed NO_REPLY message.

V1 statistics include accepted/sent, received, ACKed, NACKed, redelivered,
dropped, discarded and no-reply counts, with no-reply counters broken
down by terminal reason where practical. Statistics are cumulative for the
queue lifetime and reset only when the queue resource is closed/released.

## 6. Send lock (pause/resume producers)

The queue itself remains open and consumers/inspection continue normally while
sending is locked.

- `mq.sendLock(queue)` prevents subsequent `send`/`trySend` acceptance.
- A sender already suspended because the queue was full is woken when the
  lock is applied and receives a deterministic `mq.send-locked` result/error;
  it must not remain asleep until unlock.
- `trySend` returns `false` while locked.
- `receive`, `tryReceive`, `ack`, `nack`, `count`, `get`, `drop`,
  `getNRs`, `getById`, `requeue`, `discard` and `state` remain
  available while send-locked.
- `mq.sendUnlock(queue)` re-enables sends and wakes eligible blocked senders.
- Lock ownership is task-scoped: one task owns the send lock; repeated lock by
  the same task is idempotent, another task cannot silently steal it, and only
  the owner may unlock. If the owner terminates, runtime cleanup releases the
  lock and wakes senders. This avoids a stranded administrative lock.

This is a temporary producer gate, not a resource close. A queue can be locked
and unlocked repeatedly throughout its lifetime.

## 7. Resource close and handle lifetime

FlatL uses `close()` to release resources. Accordingly, `mq.close(queue)` is
the final resource-release operation and invalidates the handle; it does not
mean “stop producers but keep the queue around”. Temporary producer control
uses `mq.sendLock()` / `mq.sendUnlock()`.

To avoid silent data loss, `mq.close()` succeeds only when the queue has no
READY, IN_FLIGHT or NO_REPLY messages, no blocked senders/receivers, no active
send-lock owner and no other live task handle references (apart from the
closing caller). Applications can use `mq.drop()` for READY/NO_REPLY messages,
but IN_FLIGHT deliveries must first be settled or their owners must terminate
and the resulting NO_REPLY messages be explicitly recovered/discarded. A
non-empty or busy queue returns `mq.close-busy` and remains fully usable.

There is no reopen operation after `mq.close()`: the resource has been freed.
To resume sends before close, use `mq.sendUnlock()`. To create a fresh queue,
call `mq.create()` and receive a new handle/ID.

Task spawn arguments and API use retain runtime-owned queue handle references
using the same conservative model as other runtime resources. Terminal
cleanup releases task references, moves unsettled deliveries to NO_REPLY and
releases a task-owned send lock exactly once. Runtime destruction frees all
queue records only after tasks/workers have stopped and joined.

## 8. Backpressure and scheduler integration

- `send` waits only when `total == capacity` and the queue is not send-locked.
- `receive` waits only when READY is empty; NO_REPLY messages are not
  deliverable until explicitly requeued.
- Waiters are FIFO within each direction. Freed capacity wakes the oldest
  eligible sender; newly READY messages wake the oldest eligible receiver.
- A wake means retry the original operation unless the implementation performs
  an explicit direct handoff under the scheduler mutex.
- The existing typed runtime wait graph models queue capacity and READY-message
  availability using distinct per-queue resource vertices. A blocked sender has
  a task-to-capacity edge; capacity points to active tasks owning IN_FLIGHT
  deliveries. A blocked receiver has a task-to-message-availability edge; when
  the queue is full and has no READY messages, message availability points to
  blocked senders that can publish after capacity is released. This allows
  cycles to cross multiple queues and existing task/lock/Barrier dependencies.
- An ordinary receiver waiting on an empty queue is not itself a deadlock: no
  producer edge is invented for runnable or not-yet-started tasks. The
  availability-to-sender edge exists only for a sender already parked on a
  completely full queue with no READY messages. NO_REPLY occupancy has no live
  task owner edge because recovery/discard is an explicit administrative action.
- MQ blocking waits are rejected with `mq.deadlock` when the proposed
  task-to-resource edge closes a cycle. Wait-graph construction failure is
  fail-closed, matching the existing runtime policy. Waiting while owning an
  explicit Channel transaction remains rejected with
  `mq.wait.channel-transaction`.
- Queue transitions, waiter membership, in-flight ownership, send-lock owner
  and task references are serialized under the runtime scheduler mutex
  initially. Payload copying/allocation must not execute FlatL code while
  holding that mutex.
- No queue wait may occur while the task owns an explicit Channel transaction.

## 9. Payload ownership and validation

- Scalars, strings, LIST and OBJECT payloads use established FlatL deep-copy
  rules between VM pools and runtime-owned queue storage.
- Receiving performs a second deep copy into the consumer VM.
- File handles and other non-copyable VM resources are rejected unless a
  separate transfer contract is approved.
- Any supported FlatL value is accepted, not only OBJECT.
- Capacity is a message-count limit in V1. A maximum owned-byte budget should
  be considered before production use and must not be estimated by counting
  only top-level values.
- Allocation failure leaves queue state, waiter state and payload ownership
  unchanged.

## 10. Proposed diagnostics

Names must follow existing native panic conventions; exact spelling is to be
confirmed during implementation:

- `mq.handle.invalid`
- `mq.capacity.invalid`
- `mq.queue.full` (for nonblocking result where appropriate)
- `mq.send-locked`
- `mq.send-lock.owner`
- `mq.delivery.invalid`
- `mq.delivery.not-owner`
- `mq.delivery.already-settled`
- `mq.message.not-found`
- `mq.message.not-no-reply`
- `mq.payload.unsupported`
- `mq.deadlock`
- `mq.wait.channel-transaction`
- `mq.close-busy`
- `mq.alloc`

## 11. Later phases (not V1)

- **Batch enqueue:** `mq.sendMany(queue, messages)`; recommended all-or-nothing
  acceptance so a partial batch cannot surprise the caller.
- **Queue-to-queue move:** `mq.move(source, destination, count)`; should be
  atomic across both queues, preserve FIFO ordering and IDs, and never expose
  a window where a message has been removed from the source but not accepted
  by the destination.
- **Retry policy / DLQ:** configurable attempts, delay/backoff and dead-letter
  handling, only after V1 NO_REPLY and manual recovery are stable.
- **Byte budget:** optional total payload memory limit in addition to message
  count capacity.

## 12. Implementation phases and acceptance tests

### Phase A — Core bounded queue

- Runtime-owned queue registry, handle references and payload-copy lifecycle.
- FIFO send/receive, try variants, count/get, drop and state.
- Send lock/unlock, close-busy rules, scheduler-aware waiters and wait-graph
  edges.
- Cooperative and native worker-pool tests.

### Phase B — Delivery settlement and no-reply transition

- Delivery envelopes, task-owned in-flight tracking, ACK/NACK.
- ACK deletion and memory/capacity release.
- NACK requeue/discard.
- OK/FAIL/PANIC/CANCEL without settlement transitions to NO_REPLY exactly
  once; no automatic requeue.
- getNRs/getById/requeue/discard and stable message IDs.
- Capacity accounting across READY/IN_FLIGHT/NO_REPLY.

### Phase C — Lifecycle, stress and portability

- Multi-producer/multi-consumer stress, bounded-memory checks and fairness.
- Send lock/unlock while senders are blocked; lock-owner termination.
- Close-busy, reference tracking, spawn rollback, task terminal cleanup,
  cancellation races and runtime teardown.
- ASan/UBSan/LeakSanitizer and TSan focused coverage.
- Cooperative WASM build and browser E2E; no pthread dependency.

The focused test matrix includes FIFO, exact capacity, blocked sender/receiver,
try operations, non-destructive snapshots, drop preserving IN_FLIGHT, ACK
freeing memory/capacity, NACK requeue/discard, terminal no-reply transition for all
four outcomes, NO_REPLY listing and payload lookup, manual requeue/discard,
message-ID stability, send-lock wakeup/ownership, close-busy, deadlock cycles,
Channel transaction wait rejection, allocation rollback, cooperative/WASM and
native worker-pool execution.

## 13. Approved decisions (Archive 582; public names refined in Archive 583)

1. Module name is `mq` (Message Queue), separate from scheduler queues,
   `task.spawnFor()` event queues and Channels.
2. Delivery is manual ACK/NACK. ACK permanently deletes the queue-owned
   message copy and releases capacity.
3. Capacity counts READY + IN_FLIGHT + NO_REPLY.
4. A task terminal outcome of OK, FAIL, PANIC or CANCEL without ACK/NACK moves
   its deliveries to NO_REPLY. No implicit ACK and no automatic requeue.
5. NO_REPLY messages are inspected with `mq.getNRs()`; payload is
   copied with `mq.getById(queue, messageId)`; manual recovery/removal uses
   `mq.requeue()` and `mq.discard()`.
6. `mq.count()` counts READY only; `mq.get()` returns non-destructive FIFO
   copies including IDs; `mq.drop()` removes READY and NO_REPLY, preserving
   IN_FLIGHT.
7. `mq.state()` reports all three message-state counts, capacity, waiters,
   send-lock state and statistics.
8. `mq.sendLock()` / `mq.sendUnlock()` pause and resume producers without
   closing the queue; lock ownership is task-scoped and terminal cleanup
   releases a task-owned send lock.
9. `mq.close()` is the FlatL resource-release operation and invalidates the
   handle. There is no `mq.destroy()` and no graceful close/drain state. Close
   is rejected while messages, waiters, lock ownership or other task refs
   remain; callers must explicitly settle/drop/recover first.
10. Batch enqueue and atomic queue-to-queue move are later phases, not V1.
11. The unsettled-delivery terminal state is named `NO_REPLY`; list its IDs and
    metadata with `mq.getNRs(queue, count)`, and retrieve a message payload by
    ID with `mq.getById(queue, messageId)`. These names replace the earlier
    `ABANDONED`, `mq.getAbandoned()` and `mq.getMessage()` terminology.

No runtime implementation is included in Archive 582 or this Archive 583
terminology revision. Implementation begins from this approved contract in the
next implementation archive.


## 14. Archive 587 — Phase A1: bounded storage primitive

Archive 587 starts Phase A with an internal storage engine in `flat_mq`:

- Runtime-independent queue storage has a positive fixed capacity, monotone
  queue-local message IDs, FIFO READY ordering and queue-owned payload pools.
- `send`/`try_send` deep-copy arbitrary supported values into queue-owned
  storage; capacity exhaustion returns a nonblocking full result.
- `receive`/`try_receive` deep-copy into the consumer pools and mark the
  original queue message IN_FLIGHT with its consumer task ID.
- READY snapshots are copied without consuming messages; READY count and
  READY-only drop preserve IN_FLIGHT entries.
- The producer lock is task-owned, idempotent for its owner, rejects another
  owner, and rejects sends while held.
- Queue state reports capacity, READY/IN_FLIGHT counts, total/available
  capacity and producer-lock ownership.

This is deliberately the storage/core substep, not completion of Phase A. The
public `mq.*` native module, runtime handle registry and task reference tracking,
scheduler-aware blocked send/receive waiters, wait-graph edges, Channel
transaction guard, runtime teardown integration and full close-busy semantics
are still pending. Delivery settlement (ACK/NACK) and NO_REPLY remain Phase B.

Focused coverage: `flvm#179` validates bounded capacity, deep-copy isolation
for nested LIST payloads, FIFO receive, non-destructive snapshot, READY-only
drop, IN_FLIGHT preservation, send-lock ownership and state accounting.


## 15. Archive 588 — Phase A2: runtime-owned queue registry and host API

Archive 588 connects the storage primitive to `FlatRuntime` without yet
exposing the public FlatL `use native mq` module or introducing scheduler
waiters:

- Added a runtime-owned MQ registry with monotonically allocated runtime-local
  queue IDs. Queue storage remains separate from the scheduler ready queue,
  Channels and `task.spawnFor()` event queues.
- Added the host-facing `flat_mq_runtime.h` API for create, send/try-send,
  receive/try-receive, count, non-destructive indexed get, READY-only drop,
  state, send-lock/unlock and close. Runtime operations are serialized under
  the scheduler mutex and delegate payload storage/copying to `flat_mq`.
- A runtime with a live MQ registry entry is busy for direct
  `flat_runtime_destroy()`. Empty, unlocked queues can be explicitly closed;
  close removes the registry entry and invalidates the ID. Scheduled-run
  teardown reclaims remaining queues after task cleanup.
- Added `flvm#180` for runtime registry creation, queue operation forwarding,
  snapshots, drop, close invalidation, send-lock lifecycle and runtime busy
  semantics.

Validation: `make -j2` PASS; `bin/run_tests 'flvm[179,180]' -e` PASS (2/2);
`make docs` PASS (84 sections).

This is a runtime/host API milestone, not completion of Phase A. Still pending:
public native module parsing/dispatch and `use native mq`; task-held queue handle
references including spawn-argument retention and rollback; terminal task
cleanup for producer locks; scheduler-aware FIFO blocked sender/receiver queues
with wake/retry and wait-graph edges; Channel-transaction wait guard; and
close-busy checks for waiters and other task references. Phase B ACK/NACK and
NO_REPLY remain deferred.


## 12. Implementation checkpoint — Archive 589 (Phase A3a)

The first public native-module slice is now implemented and exercised through a
runtime-scheduled FlatL program. `use native mq` is recognized as a built-in
module, and the following operations are available:

- `mq.create(capacity)`
- `mq.trySend(queue, payload)` — returns `true` when accepted and `false`
  when full or send-locked; it never suspends.
- `mq.count(queue)`
- `mq.drop(queue)`
- `mq.sendLock(queue)` / `mq.sendUnlock(queue)`
- `mq.close(queue)`

The native module uses the runtime task bridge; it does not expose a raw pointer
or queue storage to FlatL. MQ is declared `THREAD_SAFE` at the native-module
capability layer because each runtime operation is serialized by the runtime
lock and queue storage has its own synchronization.

This is deliberately a partial public API slice, not completion of Phase A.
`mq.send()` / `mq.receive()` blocking behavior, `mq.tryReceive()` and delivery
envelopes, task-held queue references, send-lock owner terminal cleanup,
waiters/wakeups, wait-graph integration and full close-busy accounting remain
pending. Do not treat this checkpoint as MQ V1 complete.


## 13. Event-driven MQ consumers through `task.spawnFor()`

The user approved one delivery shape and one settlement model for both pull and
event-driven consumers:

- `mq.receive(queue)` and `mq.tryReceive(queue)` return the same envelope:
  `{ messageId, payload }` (or `null` from the nonblocking try variant when
  the queue is empty).
- A `task.spawnFor()` subscription to the MQ `message` event receives that
  exact same envelope as its event payload. It must not unwrap the payload or
  invent a second MQ-specific handler argument format.
- Both consumption styles use the same `mq.ack(queue, messageId)` and
  `mq.nack(queue, messageId, requeue)` operations. If a handler's task reaches
  a terminal state without settling its delivery, the message transitions to
  `NO_REPLY`; task success alone is not an implicit ACK.
- A long-lived worker is expressed as an event handler subscription, not a
  FlatL `while true` polling loop. For example, using the existing
  `task.spawnFor(sourceId, sourceKind, eventName, #handler, options?)` shape:

  ```flat
  task.spawnFor(queue, 'mq', 'message', #processOrder, { mode: 'serial' })
  ```

  The handler receives `msg` as the event envelope, processes `msg.payload`,
  and settles `msg.messageId`. `mode = 'serial'` processes one delivery at a
  time in order; parallel mode is subject to the MQ delivery/concurrency and
  capacity rules.
- The MQ runtime must remain the authority for READY/IN_FLIGHT ownership and
  ACK/NACK. Event-broker integration must not create a second copy of a
  message that can be delivered to another consumer while the first delivery
  is unsettled. Queue capacity and the configured subscription dispatch
  limits must remain respected.
- MQ V1 permits exactly one `task.spawnFor()` message subscription per queue.
  The subscription may use `mode = 'serial'` or `mode = 'parallel'`; parallel
  delivery is bounded by the existing `maxActive` option. Multiple competing
  subscriptions/consumer groups on one queue are deferred beyond V1.

This is an approved API/behavior decision, not a claim that the `mq` event
source is already implemented. Phase A work must add broker registration,
queue-to-event wakeup and delivery ownership integration before this example
can run.


## 14. Implementation checkpoint — Archive 590 (Phase A3b)

Added the public nonblocking `mq.tryReceive(queue)` operation through the
FlatTaskNativeBridge and native dispatcher. It returns `null` when the queue
is empty; otherwise it returns an envelope object with numeric `messageId`
and the copied `payload`. The payload is retained by the envelope after the
temporary receive value is released. The operation uses the existing runtime
`flat_runtime_mq_try_receive()` path and transitions the queue message to
`IN_FLIGHT`.

Added `flvm#182` for public FlatL delivery, envelope fields and the empty-queue
path. Validation: `make -j2` PASS; `bin/run_tests 'flvm[182]' -v` PASS (1/1).
The test deliberately leaves the delivery unsettled because ACK/NACK are not
yet implemented; therefore explicit close correctly remains busy until
Phase B settlement exists.

Next: integrate MQ as an event source for `task.spawnFor()` so handler
subscriptions receive the same `{messageId, payload}` envelope, then add
task-held queue references and cleanup. Blocking scheduler-aware `send` /
`receive`, ACK/NACK/NO_REPLY, waiters and wait-graph work remain pending.
MQ V1 is not complete.

## 15. FlatL type-system boundary — user clarification (Archive 591)

The delivery envelope is an ordinary FlatL `object`. MQ does not introduce a
new VM value tag, language type, native-only opaque value, or special handler
parameter type. In particular, there is no `Message`, `Envelope` or
`MQMessage` type.

The standard object has exactly these public fields in V1:

```flat
{
    messageId: 42,
    payload: { ... }
}
```

- `messageId` is a normal numeric FlatL value.
- `payload` is the original user value, copied according to the existing
  FlatL value/container ownership rules. It may be any value already supported
  by FlatL; MQ does not constrain it to an object.
- `msg` in either a pull consumer or an event handler is an ordinary object
  and can be inspected with the existing object module and normal property
  access. The envelope itself is built with the existing object machinery.

This applies identically to `mq.receive()`, `mq.tryReceive()` and the event
payload delivered to `task.spawnFor(queue, 'mq', 'message', #handler, ...)`.
The event broker must pass the envelope object unchanged as the handler's
first argument. It must not unwrap `payload`, add a second MQ-specific value
type, or require special VM syntax.

This is a user-confirmed language compatibility constraint and is part of the
MQ V1 public contract.


## 16. MQ event subscription registration — Archive 592 (Phase A3c1)

The runtime now recognizes `sourceKind = 'mq'` as a reserved queue-backed
event source for `eventName = 'message'`. Registration requires an existing
runtime-owned queue and rejects any second MQ message subscription for that
queue. This enforces the user-approved V1 single-subscription rule before
queue-to-handler delivery is wired into the scheduler. Existing event sources
remain unchanged.

`flvm#183` exercises registration, duplicate rejection, unsubscribe and queue
close. This is only the registration/uniqueness slice: messages are not yet
pulled from MQ and dispatched to the handler by the scheduler. Queue wakeup,
envelope delivery, `maxActive` integration, ACK/NACK and NO_REPLY ownership
remain pending.


## 17. MQ event delivery through the scheduler — Archive 593 (Phase A3c2)

The runtime scheduler now treats a registered `('mq', 'message')` subscription
as ready when its underlying MQ queue has READY messages. Successful `mq.send`
/`mq.trySend` publication wakes the runtime ready queue so the event dispatcher
can observe newly available work. The dispatcher claims one FIFO message from
MQ and builds the standard FlatL object envelope `{messageId, payload}`.

Delivery ownership is first held under a temporary subscription token while
the handler task is constructed in CREATED state. Before the task is made
runnable, ownership is transferred to the new handler task ID. If task creation
or publication fails, the claimed message is returned to READY. Thus the event
broker does not publish an independent copy of the message and cannot dispatch
the same claimed delivery to another handler. `serial` and `parallel`
subscriptions use the existing `active_handlers` / `max_active` accounting.

`flvm#184` validates scheduler-driven delivery of the ordinary envelope object
to a subscribed handler through the C runtime API. `flvm#185` exercises the
public FlatL `task.spawnFor()` call end-to-end. Both handlers read `messageId`
and `payload` using the existing object module. ACK/NACK and terminal-task `NO_REPLY`
settlement are not yet implemented; the focused C test explicitly releases its
IN_FLIGHT delivery after validating handler execution.

Validation: `make -j2` PASS; `make docs` PASS (84 sections); focused
`bin/run_tests 'flvm[179,180,181,182,183,184,185]' -v -e` PASS (7/7).
No full suite was run.

Next: integrate ACK/NACK and `NO_REPLY` terminal cleanup, then continue with
queue references, blocking scheduler-aware `send`/`receive`, FIFO waiters and
wait-graph integration. MQ V1 remains incomplete.


## 18. Explicit delivery settlement — Archive 594 (Phase B1)

The first Phase B slice adds explicit ownership-checked settlement for
`IN_FLIGHT` messages:

- `mq.ack(queue, messageId)` permanently removes the addressed message and
  releases its capacity. Only the task that currently owns that delivery may
  ACK it. The payload copy already delivered to the consumer remains owned by
  that consumer's VM and is not invalidated by ACK.
- `mq.nack(queue, messageId, true)` returns the same message to the READY FIFO
  head, preserving its message ID and queue-owned payload. Only the current
  delivery owner may NACK it.
- `mq.nack(queue, messageId, false)` permanently removes the message and
  releases capacity.
- ACK/NACK against a non-existent message, a non-IN_FLIGHT message, or a
  delivery owned by another task fails deterministically (`mq.ack.not-owner`
  / `mq.nack.not-owner`).
- Requeue is immediate and does not create a new message ID. The next receive
  is a fresh delivery attempt; attempt/redelivered metadata is a later slice.

This Archive 594 slice implements manual settlement and its queue/runtime/
FlatL native paths. Automatic terminal-task conversion of unsettled deliveries
to `NO_REPLY` is still pending; until that follow-up is implemented, a task
that terminates without settlement leaves its delivery `IN_FLIGHT`. This is a
known temporary implementation gap, not the final V1 contract. The final V1
contract remains: terminal completion/failure/panic/cancellation without
ACK/NACK moves the delivery to `NO_REPLY`, never implicitly ACKs or retries it.

`flvm#185` now also ACKs its event-handler delivery through the public native
API, validating that the handler task is recognized as the current owner.
`flvm#186` covers NACK-with-requeue, ACK deletion, NACK-with-discard and
capacity/count transitions through the public FlatL native API. Focused test
validation is recorded in the implementation status and roadmap.

## 19. Terminal delivery settlement — Archive 595 (Phase B2a)

MQ event-handler tasks now retain the queue ID and message ID for the delivery
whose ownership was transferred to that task. When the handler reaches any
terminal scheduler state (normal completion, failure/panic, or cancellation),
the runtime attempts a one-shot transition from `IN_FLIGHT` to `NO_REPLY` using
the task ID as the current delivery owner.

- An explicit ACK or NACK removes or requeues the delivery first; the later
  terminal cleanup therefore has nothing left to transition and is harmless.
- A handler that terminates without settlement moves its message to `NO_REPLY`.
- `NO_REPLY` continues to count against queue capacity and total ownership.
- The transition clears the consumer owner; the message is no longer ACK/NACK
  eligible by the former handler.
- Repeated terminal cleanup cannot increment `no_reply` twice because the
  transition accepts only `IN_FLIGHT` owned by the task.

This slice adds the storage state transition and hooks it into the common
terminal handler cleanup path. Public `mq.getNRs`, `mq.getById`, `mq.requeue`
and `mq.discard` inspection/recovery APIs remain the next Phase B slice.
Direct `mq.receive()` task deliveries will use the same terminal tracking when
that scheduler-aware blocking receive path is implemented.


## 9. Archive 596 implementation notes — Phase B2b foundation

- Queue messages now retain delivery `attempts`, the last consumer task ID and the terminal `NO_REPLY` reason (`OK`, `FAIL`, `PANIC`, `CANCEL`).
- Each successful delivery increments `attempts`; requeue preserves the counter and stable message ID.
- Added internal queue and runtime primitives to enumerate NO_REPLY metadata, copy a READY/NO_REPLY payload by ID, requeue a NO_REPLY message, and discard one NO_REPLY message.
- Runtime terminal cleanup maps task termination to the explicit NO_REPLY reason.
- Public FlatL native wrappers (`mq.getNRs`, `mq.getById`, `mq.requeue`, `mq.discard`) are not yet exposed in this increment and remain the next implementation step.

## MQ V1 Phase B3b — FlatL retry policy configuration and spawnFor regression fix — Archive 600 (2026-12-04)

- Exposed the existing queue retry ceiling through the public native API
  `mq.setRetryPolicy(queue, { maxAttempts })`. The options value is a standard
  FlatL OBJECT; no new value type or message envelope was introduced.
- `maxAttempts` is a non-negative whole NUMBER counting total deliveries;
  zero disables automatic retry. The current options object accepts exactly
  this one key. Runtime/native bridge wiring delegates to the existing
  `flat_mq_set_retry_policy()` primitive.
- Updated `doc_src/natives/mq.md` with the public queue API and the precise
  retry behavior. Retry delay/backoff remains a future increment.
- Fixed FLVM #184: its old cleanup expected `release_delivery()` to succeed
  after the handler task had already terminated. Since terminal cleanup now
  correctly moves unsettled deliveries to NO_REPLY, the test now asserts the
  NO_REPLY count, explicitly discards that message, and then closes the queue.
- Added FLVM #191 for the public options-object API, covering configured and
  disabled (`maxAttempts: 0`) policies through a scheduled runtime.
- Validation: `make -j2` PASS; focused
  `bin/run_tests 'flvm[184,179,187,188,189,190,191]' -v -e` PASS (7/7).
  No full suite was run.

The scheduler-clock, delayed-message ordering and explicit NACK interaction
questions were resolved and implemented in Archive 601 below. No new FlatL
message or value type is introduced.


## Retry delay/backoff extension — Archive 601

The approved public options object is extended to:

```flat
mq.setRetryPolicy(queue, {
    maxAttempts: 5,
    retryDelay: 1000,
    backoff: 2,
    maxRetryDelay: 30000
})
```

- `maxAttempts` remains required and counts total deliveries, including the
  first. Zero disables automatic retry.
- `retryDelay` is the first retry delay in milliseconds; default zero preserves
  immediate retry behavior.
- `backoff` is a whole-number multiplier in `[1, 1000]`; default two. The delay
  for a retry is `retryDelay * backoff^(attempts - 1)`, saturated safely and
  clamped to `maxRetryDelay` when the cap is non-zero.
- `maxRetryDelay` is a millisecond cap; zero means no explicit cap.
- Positive-delay retries enter an internal DELAYED state. They remain part of
  total capacity but are not READY and do not block newer READY messages. When
  due, they are appended to the READY tail. Deadlines use the monotonic clock.
- Scheduler-managed MQ consumers are woken by the nearest eligible retry
  deadline. No busy-wait or per-message worker thread is introduced.
- Exhausted retries become NO_REPLY. No policy means immediate terminal
  NO_REPLY for the default retry-disabled queue; explicit NACK remains immediate
  and consumer-controlled.

## 20. Blocking send/receive scheduler integration — Archive 639

Archive 639 implements the public blocking `mq.send(queue, payload)` and
`mq.receive(queue)` native operations. Both use the same native retry/yield
contract already used by Channel contention: when the operation cannot proceed,
the runtime registers the task as a queue waiter, requests scheduler yield, and
retries the same VM native instruction after wakeup. No native worker thread is
blocked and no new scheduler suspension primitive is introduced.

Sender and receiver wait order is FIFO, tracked by task records under the
scheduler mutex. A successful send wakes an eligible receiver; ACK and other
capacity-releasing transitions wake eligible senders; NACK/recovery and delayed
retry promotion wake receivers. `sendLock` wakes blocked senders so their retry
observes the locked result instead of remaining asleep. Queue state reports
current direct sender/receiver waiter counts, and `mq.close()` rejects queues
with live blocking waiters. Cancellation/terminal cleanup clears waiter metadata.

The public `mq.receive()` result remains the existing OBJECT envelope
`{ messageId, payload }`, identical to `mq.tryReceive()` and MQ `spawnFor`
event delivery. `mq.trySend()` and `mq.tryReceive()` remain nonblocking.

Validation adds FLVM #215, which parks a consumer in `mq.receive()`, wakes it
with `mq.send()`, then fills a capacity-one queue and verifies the second
blocking send resumes only after ACK frees capacity. It also verifies direct
`mq.receive()` deliveries move to NO_REPLY when the owning task terminates
without settlement. Focused MQ tests 181–211 and 215 pass (32 selected cases).
`make -j2` passes. No full FLVM suite, sanitizer run, or actual Emscripten build
was run for this archive. FLVM #215 exercises both cooperative and native
worker-pool scheduling.

**Explicitly deferred by user decision:** MQ wait-graph integration and MQ
deadlock-cycle detection. The existing generic wait graph is not extended by
this increment.



## Archive 640 — MQ typed wait-graph integration

- Extended the existing `flat_wait_graph` vertex kinds with `MQ_CAPACITY` and
  `MQ_MESSAGES`; no separate MQ graph or scheduler wait mechanism was added.
- Runtime graph construction now includes MQ waiter edges and live IN_FLIGHT
  delivery owners. Capacity resources point to active delivery owners; a
  message-availability resource points to blocked senders only when the queue
  is full and has no READY messages.
- `mq.send()` and `mq.receive()` probe their proposed task-to-resource edge
  before parking. A cycle is rejected with `mq.deadlock`; graph allocation or
  construction failure is fail-closed. The existing Channel-transaction guard
  is now surfaced as `mq.wait.channel-transaction`.
- The model supports cross-queue cycles and mixed paths through existing
  task/lock/Barrier dependencies while avoiding ordinary empty-queue
  producer/consumer rendezvous false positives. NO_REPLY capacity without a
  live delivery owner remains an administrative recovery condition, not a
  task-to-task deadlock cycle.
- Added `mq#216` for a deterministic two-queue producer/consumer deadlock
  and extended `sync#019` with MQ typed-vertex and cycle cases. Existing
  `mq#215` remains the normal blocking rendezvous regression.


## Archive 641 — MQ task handle ownership and close-busy lifecycle

- Added a runtime-owned per-queue task-reference list, protected by the
  scheduler mutex and deduplicated per task/queue pair.
- A queue created through the FlatL `mq.create()` native is retained by its
  creating task. Numeric queue handles passed as direct task spawn arguments
  are retained for the child task.
- Spawn reference registration is transactional. If registration fails, the
  partial MQ references are rolled back; the existing task-create rollback
  path also releases MQ references if later setup/enqueue fails.
- Terminal cleanup releases MQ task references through the common task
  resource cleanup path, covering normal completion, failure, panic and
  cancellation.
- `mq.close()` from FlatL requires the caller to hold a reference and rejects
  other live task holders. Host-side close rejects any task holders. Close also
  rejects active MQ event subscriptions, in addition to existing busy queue,
  waiter, send-lock and dead-letter-reference checks.
- Failed close leaves the queue registered and usable. Successful close frees
  the queue and its reference records.
- Added `mq#217` for child-task handle retention, terminal reference release
  and successful owner close after the child exits. Updated the MQ native
  documentation with the ownership and close contract.

Validation: `make -j2` PASS; `bin/run_tests flvm[217] -v -e` PASS (1/1).
Full MQ regression, sanitizer, WASM and portability validation remain pending.


## 15. Archive 642 — Phase C1: deterministic concurrency hardening

Archive 642 adds focused regression coverage for scheduler-level MQ races without
changing the public API or introducing a new synchronization mechanism:

- A sender parked behind a full capacity-one queue is cancelled; the original
  message remains consumable and ACKable, and the cancelled sender does not
  leave a stale waiter that prevents later queue use.
- A receiver parked on an empty queue is cancelled; a later producer can send
  and the queue remains usable.
- Two producers contend for a capacity-one queue while one consumer receives
  and ACKs four messages. The test verifies exactly four successful ACKs and
  zero READY, IN_FLIGHT, NO_REPLY or total occupancy at completion.
- The scenario executes in the cooperative scheduler and in eight fresh native
  worker-pool runtimes (four workers each), exercising repeated startup,
  contention, cancellation cleanup and teardown.

This is focused deterministic regression coverage, not a proof of all possible
interleavings. ACK-vs-cancellation at the exact settlement boundary,
receive-vs-receive contention, multi-consumer stress, allocation-fault sweeps,
ASan/UBSan/TSan and WASM/browser validation remain in Phase C.

## 16. Archive 643 — Phase C2: competing consumers and post-settlement cancellation

Archive 643 adds a focused multi-consumer regression without changing the MQ
runtime implementation or public API:

- Two producers each publish 32 messages into a bounded capacity-three queue.
- Four competing consumers each receive and ACK 16 messages.
- Every consumer reports completion only after all 16 ACKs; the parent waits
  for all four completion messages before cancelling the still-live consumers.
- This exercises the terminal cleanup path after successful settlement and
  verifies that cancellation does not turn already-ACKed deliveries into
  NO_REPLY.
- The test requires all consumer tasks to finish their complete receive loops
  and verifies READY, IN_FLIGHT, NO_REPLY and total occupancy are all zero.
- The same workload runs once cooperatively and in eight fresh four-worker
  native worker-pool runtimes.

This covers competing receive operations and the deterministic
ACK-before-cancellation ordering. It is not a test of simultaneous ACK and
cancellation at the exact same instruction boundary. Allocation-fault sweeps,
that exact race, sanitizer runs for this new workload, and WASM/browser
validation remain outstanding.

Validation: `make -j2` PASS; `bin/run_tests flvm[219] -v -e` PASS. The test
executes 64 deliveries per runtime, with four consumers and eight repeated
native worker-pool runs.

## 17. Archive 644 — Phase C3: allocation-failure rollback

Archive 644 adds deterministic, one-shot allocation-failure injection at the
MQ storage boundary. The hooks live in the internal `flat_mq_test.h` header and
do not extend the FlatL native API.

Coverage includes:

- `mq.send()` message-node allocation and payload-copy failure. Both failures
  leave occupancy unchanged and do not consume a message ID; the same queue
  accepts a later send.
- `mq.receive()` consumer-counter allocation and payload-copy failure. The
  message remains READY, no IN_FLIGHT ownership is published, and a later
  receive succeeds. A newly allocated consumer counter is linked only after
  payload copying succeeds, so failed receive setup rolls it back.
- NO_REPLY-to-DLQ transfer node allocation and payload-copy failure. The source
  NO_REPLY message remains intact and the destination remains empty until a
  complete copy can be published.
- READY-to-READY cross-queue transfer node allocation and payload-copy
  failure. Source and destination occupancy remain unchanged on failure.

The failure points are deterministic test hooks at MQ-owned allocation/copy
boundaries. They do not simulate every allocator call inside collection/string
pool internals; those lower-level partial-copy paths retain their own cleanup
logic and remain candidates for broader allocator instrumentation.

Added `mq#220` and `make test-mq-allocation-failures`. Validation:
`make -j2 test-mq-allocation-failures TEST_BIN=/tmp/mq_alloc_test` PASS;
`bin/run_tests flvm[220] -v -e` PASS (1/1). Full MQ suite, sanitizers and
WASM/browser validation remain pending.

## 18. Archive 645 — Phase C4: ACK/cancellation settlement boundary

Archive 645 adds `mq#221` to exercise both legal orderings between explicit
ACK and task cancellation while deliveries are owned by native worker tasks:

- Consumer task 2 receives a message and pauses before ACK. The host publishes
  a cancellation request while that delivery is still IN_FLIGHT. Terminal
  cleanup must settle it as NO_REPLY with reason CANCEL and attribute the
  cancellation to consumer task 2.
- Consumer task 3 receives and ACKs its message before pausing. The host then
  publishes cancellation while the task is still alive. The ACK must remain
  final; terminal cleanup must not recreate a NO_REPLY record for that message.
- The root waits for both terminal outcomes. The test verifies one remaining
  NO_REPLY/CANCEL message, no IN_FLIGHT or READY messages, one cancellation
  for task 2 and one ACK for task 3.
- The complete ordering is repeated in 64 fresh four-worker runtimes.

This validates the two sides of the settlement boundary and the runtime's
serialized queue transition/terminal-cleanup behavior. It does not claim to
force two threads into the same instruction-level critical-section collision;
a dedicated synchronization hook would be needed to make that narrower
interleaving deterministic. Sanitizer and WASM/browser validation remain
pending.

Validation: `bin/run_tests flvm[221] -v -e` PASS (1/1). The test runs 64
fresh worker-pool runtimes and checks both ACK-before-cancel and
cancel-before-ACK outcomes in every runtime.


## 19. Archive 646 — MQ suite separation

The MQ regression cases have been moved from the general `flvm` suite into
`mq`. Their case IDs are preserved (179–211 and 215–221), and their case
directories now live under `test/cases/mq/`. Run the full MQ set with
`bin/run_tests mq -v -e`. The `categ` values are unchanged; this is test-suite
organization only and does not change MQ runtime behavior or public APIs.


## 20. Archive 647 — Phase C5: concurrent settlement correctness stress

Archive 647 adds `mq#222`, a functional concurrency stress regression (not a
benchmark). Four producers each publish 64 messages to a capacity-7 queue;
eight competing consumers each receive and ACK a fixed cohort of 32 messages.
The root waits for all producers and consumers, then checks the queue snapshot
for zero READY, IN_FLIGHT, NO_REPLY and total messages before closing it.

The scenario runs once with the cooperative scheduler and ten fresh native
four-worker runtimes. It deliberately does not collect throughput, latency or
performance measurements. Its purpose is to exercise bounded-capacity
backpressure, producer contention, consumer competition and concurrent ACK
settlement while asserting that all expected consumer work completes and no
message remains unsettled.

Validation: `bin/run_tests mq[222] -v -e` PASS (1/1); `bin/run_tests mq -v -e`
PASS (41/41); `make -j2` PASS; `make docs` PASS (85 sections).
Sanitizers and WASM/browser validation remain separate follow-up checks.

## 21. Archive 648 — Phase C6: concurrent NACK/requeue settlement

Added `mq#223` to exercise explicit `mq.nack(queue, messageId, true)` under
bounded-capacity producer/consumer concurrency. Four producers publish eight
messages each. Four consumers each perform nine deliveries: each consumer
NACKs its first delivery for immediate requeue, then ACKs eight deliveries.
The test verifies per-consumer counters (`delivered=9`, `nacked=1`, `acked=8`)
and checks that the queue finishes with zero READY, IN_FLIGHT, NO_REPLY and
total messages. It runs once cooperatively and ten times in fresh native
four-worker runtimes. This is a correctness regression, not a benchmark; it
does not collect throughput or latency.

The scenario intentionally allows a requeued message to be claimed by any
competing consumer. It validates that the aggregate 32 accepted messages are
ultimately ACKed after four explicit NACK/requeue transitions, without leaving
an unsettled message behind.
