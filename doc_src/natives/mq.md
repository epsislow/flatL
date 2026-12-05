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

## Functions

| Call | Arguments | Returns | Behavior |
|---|---|---|---|
| `mq.create(capacity)` | Positive whole NUMBER | NUMBER — queue ID | Creates a bounded queue in the current runtime |
| `mq.trySend(queue, payload)` | Queue ID and any existing FlatL value | BOOL | Enqueues a deep copy when capacity is available; returns false when full |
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
| `mq.count(queue)` | Queue ID | NUMBER | Returns the number of READY messages only |
| `mq.drop(queue)` | Queue ID | NUMBER | Removes READY messages only; IN_FLIGHT, DELAYED and NO_REPLY messages remain |
| `mq.close(queue)` | Queue ID | BOOL | Closes an empty, unlocked queue |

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
