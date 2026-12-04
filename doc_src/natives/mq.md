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
| `mq.getNRs(queue, count)` | Queue ID and maximum result count | LIST of metadata OBJECTs | Non-destructively lists NO_REPLY metadata |
| `mq.getById(queue, messageId)` | Queue ID and message ID | Payload copy | Copies a READY, delayed-retry or NO_REPLY payload without changing queue state |
| `mq.requeue(queue, messageId)` | Queue ID and NO_REPLY message ID | BOOL | Moves the message to READY at FIFO head, preserving ID and payload |
| `mq.discard(queue, messageId)` | Queue ID and NO_REPLY message ID | BOOL | Permanently deletes the message and releases capacity |
| `mq.count(queue)` | Queue ID | NUMBER | Returns the number of READY messages only |
| `mq.drop(queue)` | Queue ID | NUMBER | Removes READY messages only; IN_FLIGHT, DELAYED and NO_REPLY messages remain |
| `mq.close(queue)` | Queue ID | BOOL | Closes an empty, unlocked queue |

## Automatic retry

`maxAttempts` counts total deliveries, including the first delivery. For example, `maxAttempts: 3` permits at most three handler deliveries. `0` disables automatic retry. `retryDelay` is the first retry delay in milliseconds and defaults to `0` (immediate retry). `backoff` is an integer multiplier from `1` through `1000` and defaults to `2`. `maxRetryDelay` is an optional cap in milliseconds; `0` means no explicit cap. All values must be non-negative whole NUMBERs within FlatL's exact integer range.

When a scheduler-created MQ handler terminates without ACK/NACK:

- `FAIL` and `PANIC` automatically schedule the same message for retry when retry is enabled and `attempts < maxAttempts`. With `retryDelay: 0`, it is immediately placed at the READY head for backward compatibility. With a positive delay, it enters an internal delayed state and becomes READY at the FIFO tail when due; newer READY messages are not blocked.
- When the retry ceiling is reached, the message moves to NO_REPLY.
- `OK` and `CANCEL` move directly to NO_REPLY and are not automatically retried.
- Message ID and payload remain stable; delayed retries continue to occupy total queue capacity but do not count as READY; the next delivery increments `attempts` and records its consumer task ID. The scheduler uses monotonic deadlines and does not busy-wait.
- `NO_REPLY` continues to occupy queue capacity until requeued or discarded.

This policy applies to terminal outcomes of scheduler-dispatched MQ handler tasks. Explicit `mq.nack(..., true)` remains a consumer-controlled immediate requeue operation and is not delayed by this policy.

A handler that completes normally is not implicitly ACKed. Applications should explicitly ACK successful processing, or NACK when they intentionally want to requeue/discard the delivery.
