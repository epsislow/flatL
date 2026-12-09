# Plan 213 — Native WSS Client Shutdown Lifecycle

## Goal

Make native WSS client cleanup deterministic and bounded when the peer is
idle or does not complete the TLS shutdown exchange. Runtime and socket close
must release local resources without waiting indefinitely for a remote peer.

## Implementation

- Preserve the existing runtime-owned WebSocket event client and its reader
  thread. The reader polls WSS receive with a 100 ms deadline, observes the
  atomic stop flag after that poll, and exits before the connection is freed.
- Keep connection-level serialization: send/receive/close operations are
  serialized by `FlatWsConnection.mutex`; event-client sends are additionally
  serialized against the stop transition by the event-client mutex.
- Make native WSS TLS shutdown a bounded nonblocking two-phase
  `SSL_shutdown()` exchange. Handle `WANT_READ` and `WANT_WRITE` through the
  socket readiness poller and use a monotonic deadline derived from the close
  timeout. A missing peer `close_notify` cannot block cleanup indefinitely.
- Use the caller's timeout for the WebSocket CLOSE write as well as TLS
  shutdown, then release SSL, SSL_CTX, socket and buffered frame allocations.
- Extend `flvm#230` with an idle-peer close timing assertion and document the
  shutdown contract in `doc_src/natives/sockets.md`.

## Validation

- `make -j2 flvm flc`
- `bin/run_tests 'flvm[222-230]' -v -e`
- `bin/run_tests 'flvm[072]' -v -e`
- `bin/run_tests 'tls[019-022]' -v -e`
- `make docs`

The full suite, benchmarks, Windows/MSYS2, Termux/Android and Emscripten/WASM
builds are not part of this stage's validation.
