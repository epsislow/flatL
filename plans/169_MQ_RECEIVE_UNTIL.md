# Archive 668 — Timed MQ receive and request/reply timeout

## Goal

Add `mq.receiveUntil(queue, timeoutMs)` without changing the existing MQ
message envelope or blocking native worker threads. Reuse the FIFO receiver
waiter ordering and the runtime's monotonic timer infrastructure.

## API contract

- `mq.receiveUntil(queue, timeoutMs)` accepts a queue ID and a non-negative
  whole timeout in milliseconds.
- It first attempts to claim a READY message. A successful result is the
  existing OBJECT `{ messageId, payload }` and the message becomes IN_FLIGHT.
- If no message is ready, the current FlatL task parks in the same FIFO waiter
  order as `mq.receive()`.
- The call returns NULL if the timeout expires first. A zero timeout still
  performs the initial receive attempt.
- The original monotonic deadline is retained across spurious wakes/retries.
- Timeout expiry and message arrival are serialized under `scheduler_mutex`.
  The deadline check and message claim are also performed under that mutex.
  A timed-out waiter is unlinked before it is resumed, so a later message
  cannot wake the expired receive.
- No new FlatL value types or alternate MQ envelopes are introduced.

## Implementation

- Added the `mq.receiveUntil` native registry ID, dispatch entry, native
  argument parsing and TaskNativeBridge callback.
- Added per-task monotonic MQ receive deadline and timeout state.
- Integrated MQ deadlines into the scheduler's nearest-deadline calculation
  and timer wake pass.
- Added deadline arbitration to message wakeup and the atomic receive attempt.
- Added `examples/mq_request_reply_timeout.fl` and its FLEditor copy, using
  dedicated reply queues, OBJECT correlation fields and a bounded response
  wait.
- Updated `doc_src/natives/mq.md` and the FLEditor example manifest/catalog.

## Regression coverage

`test/cases/mq/224_mq_receive_until/` verifies delivery, NULL timeout, and that
sending after expiry leaves the late message READY rather than waking a stale
waiter. It also executes the concurrent request/reply timeout example, which
exercises a message arriving while callers are parked.

## Validation

- `make -j2`
- `bin/run_tests mq -v -e`
- `make fleditor-examples-smoke`
- `make docs`
- `bin/flatl crun -r examples/mq_request_reply_timeout.fl`
