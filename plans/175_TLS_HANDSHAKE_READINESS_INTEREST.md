# Stage 730 — TLS handshake readiness interest

## Goal

Make the next scheduler wait mask for a cooperative TLS handshake precise. A
handshake step can produce ciphertext that must be transferred to the bounded
TCP output queue. While that ciphertext remains in the TLS stream, the task
must wait for write readiness; after it is drained, it must wait for read
readiness. Waiting for READ and WRITE together is incorrect for level-triggered
pollers because an always-writable socket can repeatedly wake a task that is
actually waiting for the peer's handshake response.

## Changes

- Add `flat_tls_stream_pending_ciphertext()` as a read-only queue-size accessor.
- Add `flat_runtime_tls_peer_handshake_events()`:
  - `FLAT_IO_EVENT_WRITE` when the TLS stream still has ciphertext queued;
  - `FLAT_IO_EVENT_READ` when it needs inbound ciphertext;
  - `0` after the TLS stream reaches OPEN;
  - `-1` for invalid, absent, failed, or closed peer streams.
- Extend the existing peer-handshake-step test to check initial READ interest,
  WRITE interest after receiving ClientHello and generating a server flight,
  then READ interest after draining that flight.

## Concurrency and ownership

The readiness decision is made inside the existing peer attachment access
callback, under the TCP peer lifetime lock. It does not retain a borrowed stream
pointer and does not call scheduler APIs while the TCP registry lock is held.
The caller performs the actual `tcp_wait_io` operation after this function
returns.

## Explicit non-goals

This stage does not add the public FlatL `tls.handshake()` native, does not
suspend or resume tasks itself, and does not alter TCP read/write processing.
Incoming ciphertext still needs to be routed into the stream and outgoing
ciphertext still needs to be drained into the bounded TCP send queue by the
future runtime/native integration. It only supplies the precise readiness mask
needed to avoid writable-socket spin.

## Validation

Run all ten focused TLS Makefile targets, including
`test-tls-peer-handshake-interest`. Do not run the full project test suite.
