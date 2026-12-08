# Stage 745 — TLS Runtime Broker Backpressure End-to-End

## Goal

Exercise receive-side TLS backpressure at the real `FlatRuntimeTcp` boundary,
not only at the stream adapter or with synthetic callbacks.

## Test design

`test/cases/tls/015_runtime_backpressure_e2e/` starts a TLS listener through
`flat_runtime_tls_listen()` and connects an independent OpenSSL client over a
real TCP socket. A writer thread sends a deterministic 6 MiB payload while the
test intentionally leaves the `socket/receive` subscription unconsumed.

The subscription uses the default bounded queue. The test waits until its
occupancy reaches `FLAT_RUNTIME_EVENT_QUEUE_MAX` (256), demonstrating that the
broker has applied WAIT backpressure. It then drains events, which invokes the
existing `flat_runtime_tcp_event_consumed()` resume path. The test checks the
exact total byte count and FNV-1a checksum against the original payload.

## Invariants checked

- The broker queue reaches its configured hard capacity.
- The independent TLS writer can make progress after consumer dequeue resumes
  the runtime's read path.
- All application plaintext bytes are delivered exactly once and in order.
- The test does not depend on TLS Memory-BIO-only transfer; it uses the real
  runtime listener and socket event loop.
- Failure cleanup closes the client socket before joining the writer, avoiding
  a test hang if the writer is blocked by backpressure.

## Validation

- `bin/run_tests 'tls[15]'`: PASS.
- `bin/run_tests 'tls[14]'`: PASS.
- Additional repeated direct executions are used to check stability.

## Scope boundary

This stage validates inbound plaintext publication backpressure and resume.
It does not yet claim outbound queue saturation, exhaustive cancellation race
coverage, or the client-side `tls.connect()` implementation.
