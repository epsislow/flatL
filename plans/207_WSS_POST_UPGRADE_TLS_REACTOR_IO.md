# WSS Post-Upgrade TLS Reactor I/O

## Goal

Continue the WSS server integration after the encrypted HTTP Upgrade response.
An established peer must keep using its `FlatWsPeerTransport` for all frame I/O:
TCP peers remain unchanged, while TLS peers feed/pump ciphertext through the
TLS stream and expose only decrypted plaintext to the RFC 6455 frame reader.

## Design

- Add a registry operation that advances an established peer transport from a
  readiness notification and returns the next READ/WRITE interest mask.
- Reuse the socket-facing TLS I/O step after TLS OPEN; it continues to read
  ciphertext, feed and pump the bounded `FlatTlsStream`, and drain generated
  ciphertext to the accepted socket.
- Serialize all access to one peer transport's TLS stream with a transport-local
  mutex. Registry send and receive queues keep their existing independent locks;
  the transport mutex protects the shared TLS engine and its ciphertext/plaintext
  queues from concurrent read/write/reactor operations.
- Route runtime reactor READ readiness through the TLS I/O step before asking
  the frame reader for plaintext. Route WRITE readiness through the outbound
  frame queue and then through the TLS I/O step to flush the ciphertext produced
  by those plaintext frames.
- Keep WRITE interest enabled while either encoded WebSocket frames or TLS
  ciphertext remain pending. A queued WebSocket CLOSE is not considered flushed
  until its TLS ciphertext has left the transport queue.
- Reject the legacy synchronous registry send/receive APIs for TLS peers. They
  operate directly on raw descriptors and therefore must not be allowed to
  bypass TLS. TLS peers use queued send and event-driven frame receive.

## Scope boundaries

- No public `wss.listen()` native is exposed in this stage.
- Graceful TLS `close_notify` after the WebSocket CLOSE exchange remains a
  separate lifecycle stage. This stage guarantees the WebSocket CLOSE frame's
  ciphertext is flushed before the current close path proceeds, but does not
  claim a completed bidirectional TLS shutdown.
- No periodic or destructive `tls=0` rebuild test is added. Existing `bin/`
  contents are preserved; no cleanup of build artifacts is part of this stage.

## Validation

- Extend `flvm#225` to send a masked client text frame through the established
  TLS socket, receive the decrypted message through the registry frame reader,
  queue a server text frame, and verify the client receives the decrypted,
  unmasked server frame.
- Run focused WebSocket and WSS regression cases only; do not run the full suite.
