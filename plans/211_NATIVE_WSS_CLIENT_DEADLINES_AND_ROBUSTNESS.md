# Plan 211 — Native WSS Client Deadlines and Robustness

## Goal

Make native `wss.connect()` I/O reliably cancellable by the runtime event reader. A short receive poll must not enter a blocking OpenSSL read that can delay socket close or runtime shutdown. Apply bounded deadlines to the complete TCP/TLS/HTTP Upgrade path and to each WebSocket receive operation.

## Implementation

- Keep native WSS sockets nonblocking after TCP connection establishment.
- Drive `SSL_connect`, `SSL_read` and `SSL_write` through readiness waits for OpenSSL `WANT_READ` / `WANT_WRITE` results.
- Use a monotonic deadline across candidate TCP addresses, TLS handshake and HTTP Upgrade, rather than restarting the timeout at each phase.
- Use one monotonic deadline for a complete receive call, including fragmented TLS records and incomplete WebSocket frame headers/payloads.
- Preserve readable data when the peer closes the TCP write side (`POLLIN|POLLHUP`).
- Keep graceful close bounded; the event reader's existing 100 ms receive cadence can now return promptly when no complete frame arrives.

## Regression coverage

- `flvm#229` now has the peer send a WebSocket PING before the TEXT echo; the public FlatL WSS client must automatically return a masked PONG and continue receiving application data.
- `flvm#230` checks an incomplete frame receive timeout, a stalled TLS handshake timeout, rejection of a hostname mismatch, and rejection of an invalid `Sec-WebSocket-Accept`.
- Retain `flvm#222-228`, `flvm#072`, and TLS `tls#019-022` regressions.

## Validation boundaries

The platform `getaddrinfo()` call remains synchronous and cannot be cancelled by this transport deadline. POSIX loopback tests skip on Windows shell; Windows/MSYS2 and Termux/Android builds remain separate platform validation tasks. Full suite and benchmark categories are not part of this stage.
