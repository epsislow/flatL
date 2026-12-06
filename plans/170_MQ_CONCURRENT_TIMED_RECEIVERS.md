# Archive 669 — Concurrent timed MQ receiver stress

## Goal

Extend the `mq.receiveUntil()` regression coverage from a single timed waiter
and request/reply usage to multiple concurrent waiters sharing one bounded MQ
queue. Exercise partial delivery, timeout expiry and late sends under both the
cooperative scheduler and the native worker-pool scheduler.

## Coverage

- Eight tasks concurrently call `mq.receiveUntil()` on the same queue.
- Four oldest waiters receive four distinct queued messages and ACK them.
- Four remaining waiters expire and return NULL.
- After every waiter has completed, queue statistics must show no READY or
  IN_FLIGHT messages from the first batch.
- Four later sends must remain READY; no expired waiter may be revived by
  these messages.
- The native runtime harness repeats the worker-pool scenario ten times with
  four native workers, in addition to one cooperative run.

## Implementation

- Added `test/cases/mq/225_mq_concurrent_timed_receivers/` with a FlatL program,
  native runtime harness and `case.toml` registration.
- Added the `test-mq-concurrent-timed-receivers` Makefile target.
- No runtime implementation change was required: the new concurrent stress
  test passed against the Archive 668 deadline arbitration and waiter cleanup.

## Validation

- `bin/run_tests mq -v -e`: 44/44 PASS, including ten native worker-pool rounds
  for the new timed-receiver scenario.
- `make -j2`
- `make fleditor-examples-smoke`
- `make docs`
