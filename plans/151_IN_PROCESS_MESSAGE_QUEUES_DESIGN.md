# 151 — In-Process Task Message Queues: Approved V1 Design

## Status

**V1 design approved by the user — terminology refined in Archive 583; implementation not started.** Archive 582 records the approved behavior and Archive 583 records the final public names. The runtime remains unchanged in this
archive; the next step is implementation of the bounded queue core and its focused
tests.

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
| `mq.getNRs(queue, count)` | Return copies of metadata for up to N NO_REPLY messages, including IDs and terminal reason; non-destructive. |
| `mq.getById(queue, messageId)` | Return an owned copy of the payload for a READY or NO_REPLY message addressed by ID; never changes queue state. IN_FLIGHT access is not exposed through this administrative method in V1. |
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

Configured capacity counts **READY + IN_FLIGHT + NO_REPLY**. Every accepted
message occupies one slot until ACK, NACK without requeue, drop, discard, or
another explicit deletion. This bounds both queued work and unacknowledged or
no-reply payload memory.

- `mq.count()` counts READY only, i.e. messages currently available to normal
  consumers.
- `mq.state()` reports `ready`, `inFlight`, `noReply`, `total`, `available`,
  sender/receiver waiters, send-lock status and cumulative statistics.
- `total = ready + inFlight + no-reply`.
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
- The wait graph models queue capacity and message availability without
  diagnosing ordinary producer/consumer rendezvous as false deadlocks.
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
