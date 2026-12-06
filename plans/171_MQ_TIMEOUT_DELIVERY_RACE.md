# Archive 670 — MQ timeout/delivery race stress

## Goal

Exercise the arbitration boundary between `mq.receiveUntil()` expiry and
concurrent message publication under both cooperative and native worker-pool
scheduling. The test focuses on accounting invariants rather than assuming
which side must win a deadline race.

## Scenario

- Eight FlatL tasks call `mq.receiveUntil(queue, 1)` on one shared queue.
- Eight independent sender tasks sleep for the same short interval and publish
  one message each, creating near-deadline contention.
- A receiver that claims a message deliberately exits without ACK/NACK, so
  normal terminal cleanup classifies that delivery as `NO_REPLY`.
- A receiver whose deadline wins exits without claiming; its sender's message
  remains `READY`.
- After all tasks finish, the test requires `ready + noReply = 8`,
  `inFlight = 0`, and `total = 8`. Either race outcome is valid, but no message
  may be lost, duplicated, or left IN_FLIGHT.

## Implementation

- Added `test/cases/mq/226_mq_timeout_delivery_race/`.
- Added `test-mq-timeout-delivery-race` Makefile target.
- The native runtime harness executes one cooperative run and ten four-worker
  pool runs. It validates queue accounting invariants on every run.
- No runtime change was needed: the existing deadline arbitration and terminal
  delivery cleanup satisfy the race invariant.

## Validation

- `bin/run_tests mq[224-226] -v -e --time`
- `bin/run_tests exs_mq[1-4] -v -e --time`
- `make -j2`
- `make fleditor-examples-smoke`
- `make docs`

## Follow-up

Archive 671 is reserved for updating the `exs_mq` examples and their matching
FLEditor copies/catalog entries to demonstrate bounded request/reply waits with
`mq.receiveUntil()`. In particular, extend the correlation example without
changing the existing OBJECT payload/envelope contract.
