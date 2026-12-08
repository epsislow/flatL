# Stage 735 — TLS publication flush barrier

## Problem found during accept-path review

The existing TLS publication adapter checked only `FLAT_TLS_STATE_OPEN` before
publishing the listener `connection` and peer `open` events. TLS can reach OPEN
while the final handshake flight is still buffered in the TLS stream or queued
in the TCP peer output buffer. Publishing at that point can expose a peer before
the server's handshake response has been fully written to the socket.

## Change

- Add `flat_runtime_tcp_peer_output_pending()` to take a mutex-protected
  snapshot of bytes still queued for a live peer.
- Strengthen `flat_runtime_tls_peer_publish_ready()` to require all three:
  1. TLS stream state is OPEN.
  2. TLS stream has no pending ciphertext.
  3. TCP peer output queue has no pending bytes.
- Return `1` when publication is valid in principle but the handshake flight
  is still draining; return `-1` for invalid peers/state; call the existing
  one-shot TCP publication gate only when fully drained.
- Add a focused regression test covering non-OPEN, TLS-buffer-pending,
  TCP-queue-pending, and ready cases.

## Concurrency contract

The output-queue API returns a point-in-time snapshot under the TCP registry
mutex. The TLS handshake driver must remain the only producer of handshake
ciphertext before publication; it must not enqueue more handshake bytes after
this check. Application sends remain unavailable until the peer is published.
The actual socket callback integration must call this gate again after the
last queued handshake byte is written. This stage does not itself wire that
callback into `tcp_io_callback`.

## Scope boundary

This fixes the publication condition, not the complete TLS accept path. The
runtime still needs to drive handshake I/O from the existing TCP poller, route
post-handshake ciphertext through TLS decryption/encryption, and only then
expose application receive/send. No second event loop or per-peer task is
introduced.
