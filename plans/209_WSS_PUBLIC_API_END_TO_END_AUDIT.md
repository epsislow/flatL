# WSS Public API End-to-End Audit

## Scope

Validate the public FlatL `wss.listen()` server path over real loopback TCP/TLS
connections. The test runs a FlatL server program using `wss.listen()`,
`sockets.wsSource()`, `task.spawnFor()`, `sockets.wsServerSend()`,
`sockets.wsServerSendBinary()` and `sockets.wsServerCloseAll()`. Two independent
OpenSSL clients perform certificate-verified TLS handshakes and RFC 6455
upgrades against that server.

## Coverage

- Two simultaneous WSS clients on one listener, with independent peer event
  subscriptions and no cross-client message mixing.
- TEXT echo and BINARY echo, including a binary payload containing NUL and
  non-UTF-8 bytes.
- PING/PONG control-frame response.
- Client-initiated WebSocket CLOSE echoed by the server, followed by server TLS
  `close_notify`.
- Server-initiated `wsServerCloseAll()` sends CLOSE to the remaining peer and
  flushes TLS `close_notify`.
- A raw peer that disconnects after sending only a partial TLS ClientHello; the
  listener must remain usable for subsequent valid peers.

The C test client is intentionally independent of FlatL's WSS client transport:
it uses OpenSSL directly to validate the public FlatL server. The current
container's linked libcurl does not advertise `ws`/`wss` in
`curl-config --protocols`, so `wss.connect()` cannot be exercised end-to-end on
this build. Its compile-time API checks and plaintext-scheme rejection remain
covered by `flvm#222` and `flvm#223`. On a libcurl build advertising both
protocols, a separate public client/server round-trip should be added.

## Implementation notes

The new end-to-end PING test exposed a reactor readiness issue. The automatic
PONG enqueue enabled WRITE interest, but a subsequent frame-reader EAGAIN path
rewrote the interest mask and removed WRITE before the control frame flushed.
The runtime callback now preserves WRITE interest when it queues automatic
PONG or CLOSE responses.

The test also confirms that `sockets.wsServerCloseAll(listenerId)` stops the
listener itself; calling `sockets.wsStop()` again is invalid. The FlatL server
waits for queued CLOSE/`close_notify` output to drain before its runtime exits.

## Validation

Run the focused tests with:

```sh
make -j2 flvm flc
bin/run_tests 'flvm[222-227]' -v -e
bin/run_tests 'tls[019-022]' -v -e
```

The complete test suite is intentionally not part of this stage. No `tls=0`
rebuild test, periodic rebuild, or deletion of `bin/` artifacts is required.


## Follow-up — Archive 770

The Stage 769 limitation around the native `wss.connect()` client was resolved
by [Plan 210](210_NATIVE_WSS_CLIENT_TRANSPORT.md): native WSS now uses OpenSSL
directly and no longer requires libcurl's `ws`/`wss` protocol support. The
public FlatL client event path is covered by `flvm#229`.
