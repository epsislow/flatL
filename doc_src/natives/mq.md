# Native `mq`

The built-in `mq` module exposes bounded, runtime-owned message queues. Message payloads use the existing FlatL value types; scheduler-driven consumers receive the standard envelope OBJECT `{ messageId, payload }`.

```flat
use native mq
use native task
use native obj

#main
  queue = mq.create(16)
  mq.setRetryPolicy(queue, { maxAttempts: 5, retryDelay: 1000, backoff: 2, maxRetryDelay: 30000 })
  mq.trySend(queue, { kind: 'order', orderId: 42 }) -> accepted
  subscription = task.spawnFor(queue, 'mq', 'message', #onOrder, { mode: 'serial' })
  OK

#onOrder(message)
  obj.get(message, 'messageId') -> messageId
  obj.get(message, 'payload') -> payload
  -- Process payload, then settle the delivery explicitly.
  mq.ack(queue, messageId)
  OK
```


## Blocking send and receive

`mq.send()` and `mq.receive()` use the same scheduler retry/yield mechanism as
Channel contention. When an operation cannot proceed, the native call registers
the current task as a FIFO waiter, requests scheduler yield, and leaves the VM
instruction positioned for retry. A queue transition wakes an eligible waiter;
the original native instruction then retries and performs the operation only
when the condition is actually satisfied. No OS thread, worker thread, or
blocking mutex is held while a FlatL task waits.

- A sender waits only while the queue is at capacity. ACK, NACK-with-discard,
  administrative deletion, or another capacity-releasing transition can wake
  the oldest sender.
- A receiver waits only while READY is empty. Successful send, NACK-with-requeue,
  manual recovery, or promotion of a delayed retry can wake the oldest receiver.
- A sender that is waiting when `mq.sendLock()` is applied is woken so its retry
  observes the send-locked error; it is not left parked until unlock.
- Cancellation removes the task from the effective waiter set; terminal cleanup
  clears its queue wait metadata. `mq.close()` rejects a queue with live waiters.
- Blocking waits participate in the runtime's existing typed wait graph.
  A sender waits on queue capacity; capacity depends on active IN_FLIGHT
  delivery owners. A receiver waits on READY-message availability; when a
  queue is full with no READY messages, that resource can depend on blocked
  senders that can publish after capacity is released.
- A proposed wait that closes a real cycle is rejected with `mq.deadlock`.
  Ordinary producer/consumer rendezvous on an empty queue is not considered a
  deadlock. NO_REPLY messages do not create task-owner edges because recovery
  or discard is an explicit administrative action.
- Waiting while the task owns an explicit Channel transaction is rejected
  with `mq.wait.channel-transaction`.

The blocking calls retain the same existing envelope and message ownership
contract as `mq.tryReceive()` and `task.spawnFor()` MQ event delivery.

Example: `examples/mq_blocking_producer_consumer.fl`.

## Functions

| Call | Arguments | Returns | Behavior |
|---|---|---|---|
| `mq.create(capacity)` | Positive whole NUMBER | NUMBER — queue ID | Creates a bounded queue in the current runtime |
| `mq.send(queue, payload)` | Queue ID and any existing FlatL value | BOOL | Enqueues a deep copy; if capacity is full, suspends the current FlatL task and retries when capacity is released. It never blocks a native worker thread. Fails while send-locked or when the wait would create a deadlock (`mq.deadlock`). |
| `mq.trySend(queue, payload)` | Queue ID and any existing FlatL value | BOOL | Enqueues a deep copy when capacity is available; returns false when full or send-locked |
| `mq.sendLock(queue)` | Queue ID | BOOL — `true` | Acquires the queue-wide producer gate for the current task; while held, all sends are rejected and blocked senders are woken to observe the lock |
| `mq.sendUnlock(queue)` | Queue ID | BOOL — `true` | Releases the producer gate; only the task that acquired it may unlock it |
| `mq.receive(queue)` | Queue ID | OBJECT `{ messageId, payload }` | Claims the oldest READY message as IN_FLIGHT; if none is READY, suspends the current FlatL task and retries when a message becomes available. It never blocks a native worker thread. Fails with `mq.deadlock` if the wait closes a dependency cycle. |
| `mq.tryReceive(queue)` | Queue ID | OBJECT `{ messageId, payload }` or NULL | Claims the next READY message as IN_FLIGHT |
| `mq.ack(queue, messageId)` | Queue ID and message ID | BOOL | Permanently removes the caller-owned IN_FLIGHT delivery |
| `mq.nack(queue, messageId, requeue)` | Queue ID, message ID, BOOL | BOOL | Explicitly requeues at FIFO head or discards the caller-owned delivery |
| `mq.setRetryPolicy(queue, { maxAttempts, retryDelay, backoff, maxRetryDelay })` | Queue ID and an options OBJECT; `maxAttempts` is required, other keys are optional | BOOL | Sets the retry ceiling and optional delay/backoff in milliseconds |
| `mq.setDeadLetterQueue(sourceQueue, deadQueue)` | Two queue IDs | BOOL | Configures the destination queue for automatic and explicit dead-letter transfers; pass only valid, distinct queues and cycles are rejected |
| `mq.deadLetter(sourceQueue, messageId)` | Source queue ID and a NO_REPLY message ID | BOOL | Atomically transfers that NO_REPLY message to the configured DLQ; returns false when transfer cannot complete, leaving the message in the source queue |
| `mq.getDLQs(dlqQueue, count)` | DLQ ID and maximum result count | LIST of metadata OBJECTs | Non-destructively lists READY dead-letter metadata: messageId, reason, attempts and consumerTaskId |
| `mq.getDLQById(dlqQueue, messageId)` | DLQ ID and message ID | Payload copy | Inspects a READY dead-letter payload without changing queue state |
| `mq.requeueFromDLQ(dlqQueue, messageId, destinationQueue)` | DLQ ID, message ID and destination queue ID | BOOL | Atomically moves a READY dead letter to another queue, preserving ID, payload and delivery metadata; false means the source remains unchanged |
| `mq.discardDLQ(dlqQueue, messageId)` | DLQ ID and message ID | BOOL | Permanently removes a READY dead letter and releases its capacity |
| `mq.getNRs(queue, count)` | Queue ID and maximum result count | LIST of metadata OBJECTs | Non-destructively lists NO_REPLY metadata |
| `mq.getById(queue, messageId)` | Queue ID and message ID | Payload copy | Copies a READY, delayed-retry or NO_REPLY payload without changing queue state |
| `mq.requeue(queue, messageId)` | Queue ID and NO_REPLY message ID | BOOL | Moves the message to READY at FIFO head, preserving ID and payload |
| `mq.discard(queue, messageId)` | Queue ID and NO_REPLY message ID | BOOL | Permanently deletes the message and releases capacity |
| `mq.stats(queue)` | Queue ID | OBJECT `{ capacity, ready, inFlight, delayed, noReply, total, available }` | Returns one consistent snapshot of queue occupancy and capacity under the queue lock |
| `mq.consumerStats(queue, consumerTaskId)` | Queue ID and consumer task ID | OBJECT `{ delivered, acked, nacked, failed, panicked, cancelled, noReply, retried }` | Returns cumulative counters for one consumer task for the lifetime of the queue |
| `mq.retryStats(queue)` | Queue ID | OBJECT `{ scheduled, pending, promoted, exhausted, failed, panicked }` | Returns queue-wide retry counters and the current delayed-retry count |
| `mq.dlqStats(dlqQueue)` | DLQ Queue ID | OBJECT `{ received, pending, requeued, discarded }` | Returns dead-letter arrival, pending, recovery and discard statistics |
| `mq.count(queue)` | Queue ID | NUMBER | Returns the number of READY messages only |
| `mq.drop(queue)` | Queue ID | NUMBER | Removes READY messages only; IN_FLIGHT, DELAYED and NO_REPLY messages remain |
| `mq.close(queue)` | Queue ID | BOOL | Closes an empty, unlocked queue only when no other task or MQ event subscription retains its handle; the calling task may close its own handle. |


### Producer send gate (`mq.sendLock` / `mq.sendUnlock`)

`mq.sendLock(queue)` temporarily closes the queue to new producer sends. The
lock is owned by the calling task; a different task cannot acquire an already
owned send gate. While the gate is held, `mq.send()` fails with
`mq.send-locked` and `mq.trySend()` returns `false`. The gate does not stop
receives or settle existing deliveries.

The owner must call `mq.sendUnlock(queue)` to reopen sending. Unlock by a
different task, or unlocking a queue that the caller does not own, fails. A
queue cannot be closed while its send gate is held. Keep the lock scope short
and ensure every successful `sendLock` is paired with `sendUnlock`; do not
assume task cancellation or termination automatically releases it.

```flat
use native mq

#main
  queue = mq.create(8)
  mq.sendLock(queue)
  -- Producers are gated while this task owns the send lock.
  mq.sendUnlock(queue)
  mq.trySend(queue, { kind: 'ready' }) -> accepted
  mq.close(queue)
  OK
```

### Concurrency and cancellation

Blocking `mq.send()` and `mq.receive()` park FlatL tasks through the existing
Channel scheduler retry/yield mechanism; they never block native worker
threads. Sender and receiver waiters are FIFO. Cancelling a parked sender or
receiver removes its waiter registration during task terminal cleanup. The
queue remains usable after either cancellation.

The focused regression `mq#218` covers a capacity-one queue: cancellation of
a blocked sender, cancellation of a blocked receiver, then two competing
producers feeding one consumer. It verifies four ACKs and zero remaining
queue occupancy in cooperative mode and eight fresh four-worker native
worker-pool runs. This test supplements, but does not replace, broader
receive-vs-receive, ACK-vs-cancellation, allocation-failure and sanitizer
coverage.

### Queue handle ownership and close
See `examples/mq_handle_lifecycle.fl` for a runnable producer example that passes a queue handle to a child task, waits for completion, settles the message and closes the queue safely.


A queue created by a FlatL task is retained by its creating task. Queue IDs
passed as direct arguments to `task.spawn()` / `task.spawnFor()` are retained
for the child task or subscription lifetime. Spawn setup is transactional: if
any resource-reference registration or task enqueue fails, all references
registered for that child are rolled back. Terminal task cleanup releases its
queue references exactly once, including cancellation and failure paths.

`mq.close(queue)` is allowed from a task that owns the queue handle only when
that task is the final task holder. It fails with `mq.close-busy` while another
live task retains the handle, while an MQ `task.spawnFor()` subscription exists,
while the queue contains messages or blocking waiters, while a send lock is
owned, or while another queue references it as a dead-letter destination. A
host-side `flat_runtime_mq_close()` has no task owner and therefore fails while
any task reference exists. A failed close leaves the queue fully usable.

## Dead Letter Queue

A source queue can be configured with `mq.setDeadLetterQueue(sourceQueue, deadQueue)`. The destination must be a different existing queue. The runtime rejects direct self-reference and DLQ cycles. A configured destination remains referenced until the source is closed or the runtime API clears the association.

Only `FAIL` and `PANIC` outcomes are eligible for automatic dead lettering. With `maxAttempts: 0`, retry is disabled and a failed/panicked delivery is transferred directly to the configured DLQ. When retries are enabled, the message is transferred after the retry ceiling is exhausted. Without a configured DLQ, the message remains in `NO_REPLY`. `OK` without ACK/NACK and `CANCEL` remain in `NO_REPLY` and are not automatically transferred.

If the destination has insufficient capacity or the transfer cannot allocate/copy the payload, the original message remains in `NO_REPLY`; it is not lost. Automatic transfer falls back to `NO_REPLY`; explicit `mq.deadLetter` returns `false` so the caller can retry later. A successful transfer preserves the message ID, payload, attempts, last consumer and terminal reason, and moves the message into the destination queue as READY. `mq.deadLetter(sourceQueue, messageId)` performs the same atomic transfer explicitly for an existing NO_REPLY message. It requires a DLQ to be configured and does not accept READY or IN_FLIGHT messages.

## Automatic retry

`maxAttempts` counts total deliveries, including the first delivery. For example, `maxAttempts: 3` permits at most three handler deliveries. `0` disables automatic retry. `retryDelay` is the first retry delay in milliseconds and defaults to `0` (immediate retry). `backoff` is an integer multiplier from `1` through `1000` and defaults to `2`. `maxRetryDelay` is an optional cap in milliseconds; `0` means no explicit cap. All values must be non-negative whole NUMBERs within FlatL's exact integer range.

When a scheduler-created MQ handler terminates without ACK/NACK:

- `FAIL` and `PANIC` automatically schedule the same message for retry when retry is enabled and `attempts < maxAttempts`. With `retryDelay: 0`, it is immediately placed at the READY head for backward compatibility. With a positive delay, it enters an internal delayed state and becomes READY at the FIFO tail when due; newer READY messages are not blocked.
- When the retry ceiling is reached, the message moves to NO_REPLY.
- `OK` and `CANCEL` move directly to NO_REPLY and are not automatically retried.
- Message ID and payload remain stable; delayed retries continue to occupy total queue capacity but do not count as READY; the next delivery increments `attempts` and records its consumer task ID. The scheduler uses monotonic deadlines and does not busy-wait.
- `NO_REPLY` continues to occupy queue capacity until requeued or discarded.

This policy applies to terminal outcomes of scheduler-dispatched MQ handler tasks. Explicit `mq.nack(..., true)` remains a consumer-controlled immediate requeue operation and is not delayed by this policy.

Changing a retry policy affects future terminal decisions only. A message already in `DELAYED` keeps its scheduled monotonic deadline and is not cancelled or rescheduled by the policy update. While delayed, it has no in-flight consumer owner, so ACK/NACK cannot settle it; READY-only `mq.drop` does not remove it, and `mq.close` remains blocked while it occupies capacity.

A handler that completes normally is not implicitly ACKed. Applications should explicitly ACK successful processing, or NACK when they intentionally want to requeue/discard the delivery.


## DLQ inspection and recovery

`mq.getDLQs(dlqQueue, count)` lists the READY messages currently held by a queue configured as a dead-letter destination. Each returned object contains `messageId`, `reason`, `attempts` and `consumerTaskId`. `mq.getDLQById(dlqQueue, messageId)` returns an independent payload copy and does not claim or modify the message. These APIs reject queues that are not currently referenced as a DLQ.

`mq.requeueFromDLQ(dlqQueue, messageId, destinationQueue)` atomically moves a READY dead-letter message into a different queue as READY. It preserves the message ID, payload, attempts, last consumer and terminal reason. The destination must have capacity and must not already contain the same message ID; because message IDs are queue-local, a collision is rejected rather than silently creating ambiguous IDs. On capacity, allocation or ID-collision failure, the message remains in the DLQ and the function returns `false`. Message IDs are queue-local, so a transfer that would duplicate an existing ID in the destination is rejected rather than remapped. The same collision protection applies to automatic and manual dead-letter transfers. A successful move wakes waiting consumers.

`mq.discardDLQ(dlqQueue, messageId)` permanently removes a READY message from a configured DLQ and releases its capacity. It does not discard IN_FLIGHT messages.


## Queue statistics

`mq.stats(queue)` returns a standard FlatL OBJECT snapshot. All fields are read together while holding the queue mutex, so the counts describe one consistent instant even when producers, consumers or the retry scheduler are active. `total` includes READY, IN_FLIGHT, DELAYED and NO_REPLY messages; `available` is `capacity - total`. `mq.count(queue)` remains the READY-only count and is not replaced by `mq.stats`.

```flat
use native mq
use native obj

#main
  queue = mq.create(16)
  mq.trySend(queue, { kind: 'job' }) -> accepted
  mq.stats(queue) -> stats
  obj.get(stats, 'ready') -> ready
  obj.get(stats, 'available') -> available
  io.outln(ready)
  io.outln(available)
  mq.close(queue)
  OK
```


## Consumer statistics

`mq.consumerStats(queue, consumerTaskId)` returns a standard FlatL OBJECT containing cumulative counters for one consumer task: `delivered`, `acked`, `nacked`, `failed`, `panicked`, `cancelled`, `noReply` and `retried`. Counters are maintained by the queue under its mutex and remain available after individual messages are ACKed, NACKed, retried or removed. A consumer ID with no recorded deliveries returns an all-zero snapshot. Counters saturate at FlatL's maximum exact integer (`9007199254740991`) rather than wrapping or becoming imprecise.

`delivered` counts successful claims by that consumer. When runtime dispatch transfers a claimed delivery from a dispatcher task to its handler task, the delivery attribution moves to the handler task ID. `acked` and `nacked` count successful explicit settlements. `failed`, `panicked` and `cancelled` count handler terminal outcomes. `retried` counts automatic retry schedules caused by FAIL/PANIC; it does not count explicit `mq.nack(..., true)`. `noReply` counts terminal transitions into NO_REPLY, including a terminal FAIL/PANIC that is subsequently transferred to a configured DLQ. A FAIL/PANIC that is successfully scheduled for retry does not increment `noReply`.

```flat
use native mq
use native obj
use native task

#main
  queue = mq.create(4)
  mq.trySend(queue, { kind: 'job' }) -> accepted
  consumerTaskId = task.spawn(#consume, queue)
  task.wait(consumerTaskId)
  mq.consumerStats(queue, consumerTaskId) -> stats
  obj.get(stats, 'delivered') -> delivered
  obj.get(stats, 'acked') -> acked
  io.outln(delivered)
  io.outln(acked)
  mq.close(queue)
  OK

#consume(queue)
  mq.tryReceive(queue) -> delivery
  obj.get(delivery, 'messageId') -> messageId
  mq.ack(queue, messageId)
  OK
```


`mq.retryStats(queue)` returns a standard FlatL OBJECT. `scheduled`, `promoted`, `exhausted`, `failed` and `panicked` are cumulative queue-lifetime counters; `pending` is the instantaneous number of messages currently in DELAYED state. `scheduled` increments only when a FAIL/PANIC outcome is successfully scheduled for another attempt, whether immediately or after a delay. `promoted` increments when a delayed retry becomes READY. `exhausted` counts FAIL/PANIC outcomes that reach the configured non-zero `maxAttempts` limit; a disabled retry policy (`maxAttempts = 0`) is not considered exhausted. `failed` and `panicked` count all corresponding terminal handler outcomes, including outcomes that are subsequently retried. Counters saturate at FlatL's maximum exact integer (`9007199254740991`).

```flatL
retry = mq.retryStats(queue)
print(retry.scheduled)
print(retry.pending)
print(retry.promoted)
print(retry.exhausted)
```


### Dead-letter queue statistics

`mq.dlqStats(dlqQueue)` returns a standard FlatL OBJECT. `received`, `requeued` and `discarded` are cumulative queue-lifetime counters. `pending` is the current number of READY messages in the DLQ. A message increments `received` only after a dead-letter transfer successfully publishes it into the destination queue. `requeued` increments when a READY DLQ message is successfully moved to a recovery queue, and `discarded` increments when a READY DLQ message is successfully discarded. Failed transfers and failed administrative operations do not change these counters. Counters saturate at FlatL's maximum exact integer (`9007199254740991`).

Example: `examples/mq_dlq_stats.fl`.

### Allocation failure and queue consistency

MQ operations publish state changes only after the required message storage and
payload copy have succeeded. If `mq.send()` cannot allocate its message or copy
the payload, the queue occupancy and next message ID remain unchanged. If
`mq.receive()` cannot prepare the consumer record or copy the delivery payload,
the message remains READY and can be received again. Cross-queue DLQ and
recovery transfers publish the destination copy before removing the source
message; a failed transfer leaves the source message available for retry.

### ACK and task cancellation

An explicit ACK and terminal task cleanup are serialized by the runtime. If a
consumer is cancelled while it still owns an IN_FLIGHT delivery, cleanup moves
that delivery to NO_REPLY with reason `CANCEL`. If ACK has already succeeded,
subsequent cancellation does not recreate or reclassify the settled message.
Applications should therefore ACK only after processing has completed; a
cancellation request racing with processing may legitimately win before ACK
commits.


### Concurrent correctness stress coverage

The MQ regression suite includes a bounded-capacity multi-producer /
multi-consumer stress case. Four producers publish 256 messages while eight
consumers compete for deliveries and explicitly ACK their assigned cohorts.
The test verifies that all tasks finish and that the queue has no READY,
IN_FLIGHT or NO_REPLY messages afterward. It runs under both the cooperative
scheduler and repeated native worker-pool runtimes. This is correctness
coverage, not a benchmark: it does not measure throughput or latency.

## Concurrent NACK/requeue settlement regression

The MQ correctness suite includes a bounded-capacity multi-producer and
multi-consumer regression in which four consumers each NACK their first
claimed delivery with `requeue = true`, then ACK eight further deliveries.
Four concurrent producers publish 32 messages. The test checks each
consumer's cumulative counters (`delivered = 9`, `nacked = 1`, `acked = 8`)
and verifies that READY, IN_FLIGHT, NO_REPLY and total occupancy are all zero
when the workers finish. This exercises immediate FIFO-head requeue while
other consumers are competing for work; it is a functional regression, not a
performance benchmark.
