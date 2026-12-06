# Archive 671 — `exs_mq` timed request/reply examples

## Goal

Carry the new `mq.receiveUntil()` API into the runnable MQ example suite, so the
request/reply patterns introduced in Archives 667–668 demonstrate bounded
waiting rather than leaving callers parked indefinitely.

## Changes

- Updated `exs_mq#4` and `examples/advanced/mq/request_reply_correlation.fl` to
  use `mq.receiveUntil(replyQueue, 5000)` for each caller's dedicated reply
  queue, retaining the existing correlation ID and OBJECT envelope contract.
- Added `exs_mq#5`, based on `examples/mq_request_reply_timeout.fl`. It covers
  two successful concurrent correlated replies plus a third caller that sends
  a request to a queue with no responder and exits through the timeout path.
- Synchronized the FLEditor examples under
  `docs/fleditor_site/examples/advanced/mq/`.
- Updated the FLEditor example catalog and the advanced MQ README to describe
  bounded waits and the no-responder timeout behavior.
- The FLEditor manifest already contained both request/reply examples, so no
  new manifest entry was necessary.

## Contract retained

- Request and reply payloads remain ordinary existing FlatL OBJECT values.
- The MQ delivery envelope remains `{ messageId, payload }`.
- Correlation IDs remain application-level OBJECT fields.
- `receiveUntil()` returns the existing envelope or `null`; no new FlatL value
  type or special timeout envelope is introduced.

## Validation

- `bin/run_tests exs_mq[1-5] -v -e --time`
- `bin/run_tests mq[224-226] -v -e --time`
- `make fleditor-examples-smoke`
- `make docs`
