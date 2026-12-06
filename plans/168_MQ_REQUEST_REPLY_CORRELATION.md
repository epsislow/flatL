# Archive 667 — MQ request/reply correlation

## Goal

Demonstrate concurrent request/reply over the existing MQ and Task APIs without
adding FlatL value types or changing the standard MQ delivery envelope.

## Design

- Two callers publish OBJECT payloads into one shared bounded request queue.
- Each request includes `correlationId`, `jobId`, `value`, and the numeric ID of
  that caller's dedicated reply queue.
- Two workers compete for requests from the shared queue.
- A worker reads the standard `{ messageId, payload }` delivery envelope,
  extracts the reply queue ID, ACKs the request, and publishes the original
  OBJECT into that reply queue.
- Each caller receives only from its own reply queue, validates the
  `correlationId`, `jobId`, and `value`, then ACKs its reply.

Dedicated reply queues provide isolation; correlation IDs provide explicit
application-level identity and validation. All payloads remain existing FlatL
OBJECT values. The queue's `messageId` remains transport delivery identity and
is not substituted for the application correlation ID.

## Timeout boundary

`mq.receive()` currently has no timeout argument. This stage intentionally uses
blocking receive and does not claim timeout behavior. A later helper can
compose `mq.tryReceive()` with `task.sleep()` to implement a bounded wait, and
must define late-reply handling and cleanup explicitly.

## Validation

- Public advanced example: `bin/flatl crun -r -t 2 examples/advanced/mq/request_reply_correlation.fl`
- Independent CLI regression: `test/cases/exs_mq/004_request_reply_correlation/`
- FLEditor copy: `docs/fleditor_site/examples/advanced/mq/request_reply_correlation.fl`
- Focused MQ suite: `bin/run_tests exs_mq -v -e`
