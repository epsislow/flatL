# Stage 763 — WSS Peer Transport Adapter Foundation

## Goal

Introduce one plaintext-facing peer transport abstraction for the WebSocket
server. The current TCP path remains the default; a TLS-backed transport can
be attached to a peer without changing the RFC 6455 frame reader or outbound
frame queue.

## Implementation

- Added `FlatWsPeerTransport` with TCP and TLS variants.
- The transport does not own the native descriptor. A TLS transport may own
  its `FlatTlsStream`, with exactly one release on transport destruction.
- Added plaintext `read` / `write` operations. TCP delegates to the existing
  nonblocking WebSocket socket helpers; TLS delegates to the bounded TLS
  stream plaintext queues.
- Added explicit TLS reactor hooks: ciphertext `feed`, TLS `pump`, ciphertext
  `drain`, pending-ciphertext count, and TLS state.
- `FlatWsServerRegistry` now creates a TCP transport for each accepted peer.
  Frame input and queued outbound-frame flushing use the transport interface.
  The existing HTTP Upgrade parser still uses its TCP-only incremental API;
  TLS Upgrade integration is intentionally not exposed yet.
- Existing `ws.listen()` behavior and peer descriptor ownership remain
  unchanged.

## Focused coverage

`flvm#224` validates TCP transport metadata and a real Memory-BIO TLS
client/server handshake. It exchanges HTTP-like plaintext in both directions
through the transport abstraction, proving that the TLS transport interface
never exposes ciphertext to its caller.

## Remaining work before `wss.listen()`

- Add a reactor-driven TLS handshake state before Upgrade begins.
- Drive ciphertext socket I/O and readiness without busy loops; preserve
  bounded input/output queues and WANT_READ/WANT_WRITE transitions.
- Keep bytes read beyond the HTTP header buffered for the frame reader.
- Implement WebSocket CLOSE followed by TLS `close_notify` and bounded fallback.
- Add end-to-end WSS listener tests, including concurrent peers and teardown
  during handshake/Upgrade/frame I/O.

## Stage boundary

This stage adds the shared transport abstraction and moves registry frame I/O
onto it. It does not create TLS server streams for accepted WSS peers and does
not add `wss.listen()` yet.
