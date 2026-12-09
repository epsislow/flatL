# Stage 765 — Nonblocking TLS Handshake Driver for WebSocket Peers

## Goal

Provide the socket-facing reactor primitive needed to complete TLS on an
accepted WSS peer without blocking the runtime I/O thread. The primitive must
keep ciphertext separate from the plaintext interface used by HTTP Upgrade and
RFC 6455.

## Implementation

- Added `flat_ws_peer_transport_tls_handshake_io()` to the peer transport.
- The driver consumes socket readiness (`FLAT_IO_EVENT_READ` /
  `FLAT_IO_EVENT_WRITE`), reads bounded ciphertext chunks from the peer
  descriptor, feeds the `FlatTlsStream`, advances its handshake, and drains
  generated ciphertext back to the nonblocking socket.
- Partial socket writes are retained in a bounded per-transport output buffer;
  the driver requests WRITE readiness only while encrypted output remains.
- Ciphertext input rejected temporarily by the TLS stream's bounded-input
  contract is retained and retried after pumping; it is not dropped or read
  over by a subsequent socket receive.
- The helper is transport-local and does not change listener ownership,
  registry state, public native APIs, HTTP Upgrade or frame processing.
- Builds with `FLAT_WITH_TLS=0` retain a stub that reports unsupported without
  introducing OpenSSL dependencies into the no-TLS configuration.

## Focused coverage

Extended `flvm#224` with a nonblocking `socketpair` client/server exchange.
Both ends use real `FlatTlsStream` instances and the new socket-facing driver;
the test advances READ/WRITE readiness until both TLS streams reach OPEN.
The existing Memory-BIO test continues to verify plaintext exchange, the
incremental HTTP Upgrade parser, the 101 response and pipelined frame
preservation.

## Validation

- `make -j2 flvm` — PASS.
- `make -B -j2 tls=0 flvm` — PASS.
- `make -B -j2 tls=1 flvm` — PASS.
- `bin/run_tests 'flvm[224]' -v -e` — PASS (1/1).
- `bin/run_tests 'flvm[077,079,086,088,222,223]' -v -e` — PASS (6/6).
- `bin/run_tests 'tls[019-022]' -v -e` — PASS (4/4).
- Full suite not run.

## Remaining work before `wss.listen()`

- Store a cloned server TLS context/policy on WSS listener records.
- Instantiate one server-role `FlatTlsStream` per accepted peer.
- Integrate this handshake driver into the runtime WebSocket reactor and keep
  the peer in a TLS_HANDSHAKE state until OPEN.
- Only then start the callback-driven HTTP Upgrade parser.
- Route post-handshake ciphertext reads/writes and plaintext frame I/O through
  the same transport, including bounded backpressure and graceful
  WebSocket-close then TLS `close_notify`.
- Add real loopback WSS server/client, concurrent peer, timeout and teardown
  tests before exposing `wss.listen()`.

## Stage boundary

This stage adds and tests the nonblocking socket-to-TLS handshake driver. It does
not yet create TLS streams for accepted registry peers, integrate TLS
handshaking into the runtime WebSocket reactor, add a WSS listener policy, or
expose `wss.listen()`.
