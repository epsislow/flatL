# Archive 720 — TLS Runtime Integration Boundary

## Scope

This stage audits and freezes the integration boundary before changing `FlatRuntimeTcp`.
It does not expose a public `tls.*` API and does not change raw TCP behavior.

## Findings from archive 719

`FlatRuntimeTcp` currently owns listener and peer lifecycles in `src/common/flat_runtime_tcp.c`.
The accept path publishes `connection` and peer `open` immediately after registering the raw descriptor.
The read path publishes bytes directly through `tcp_publish_receive()`.
The write path drains the peer's existing bounded `FlatTcpBuffer` directly to the descriptor.

Therefore a TLS integration must intercept all three points:

1. Accepted server peer: create its TLS stream before it can become application-visible.
2. Read readiness: feed ciphertext, pump the TLS state machine, and publish only plaintext.
3. Write readiness: drain TLS ciphertext into the existing bounded peer output queue.

The current public `flat_runtime_tcp_listen()` has no TLS configuration argument. Attaching TLS after it returns is racy because the listener can accept a connection before the caller attaches the context. A TLS listener API must therefore create/register the listener and bind its immutable TLS context atomically, before the I/O service can dispatch accept readiness.

## Required state model

- Listener owns a reference to an immutable server `FlatTlsContext`.
- Each accepted TLS peer owns one `FlatTlsStream` created from that context.
- Peer remains in `TLS_HANDSHAKE` and is not published as `connection`/`open` until handshake completes.
- Ciphertext output uses the existing bounded peer output queue and its existing write readiness.
- Plaintext input is published through the existing receive event path, preserving its queue backpressure and pause/resume behavior.
- TLS stream and pending encrypted/plaintext data are destroyed exactly once on close, fatal error, listener shutdown, runtime cancellation, and runtime destruction.

## Locking and callback rules

Do not invoke application event handlers under the TCP registry mutex. Do not call into scheduler/task code while holding the TCP mutex. TLS pumping may occur under the peer's serialized I/O callback, but queue operations and registry mutation must retain the existing lock discipline.

## Planned implementation order

1. Add an atomic TLS-listener creation path that binds context before poller registration.
2. Add per-peer TLS lifecycle and defer application connection/open publication until handshake success.
3. Intercept reads and publish only plaintext; preserve existing receive queue backpressure.
4. Intercept writes and feed encrypted output into the existing bounded send queue.
5. Add TLS client connect support, including hostname verification and handshake after TCP open.
6. Add runtime-level end-to-end tests for handshake, plaintext events, send queue backpressure, abrupt EOF, cancellation, and cleanup.

## Validation performed for this boundary stage

The existing isolated TLS tests were rerun successfully:

- `make test-tls-foundation TEST_BIN=/tmp/tlsf720`
- `make test-tls-stream TEST_BIN=/tmp/tlss720`
- `make test-tls-tcp-bridge TEST_BIN=/tmp/tlsb720`
- `make test-tls-tcp-loopback TEST_BIN=/tmp/tlsl720`

These tests validate the TLS engine, stream, callback bridge, and raw TCP loopback only. They do **not** validate `FlatRuntimeTcp` integration. No runtime TLS behavior is claimed by this archive.

## Stage 732 — bridge handshake-ready gate

`flat_tls_tcp_bridge_create_ex()` accepts an optional one-shot handshake-ready
callback. The bridge invokes it after TLS reaches OPEN and exposes
`flat_tls_tcp_bridge_is_open()` only after successful callback completion.
This is the event-publication boundary for the eventual runtime adapter.
The existing `flat_tls_tcp_bridge_create()` remains compatible. The bridge is
now tested with a complete client/server handshake and an encrypted plaintext
round-trip. `FlatRuntimeTcp` is not yet wired to this gate in this stage.
