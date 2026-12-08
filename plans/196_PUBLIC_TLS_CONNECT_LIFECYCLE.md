# Stage 756 – Public TLS Client Lifecycle and Error Semantics

## Goal

Validate the public FlatL `tls.connect()` lifecycle at the language boundary,
not only through internal `FlatRuntime` C APIs. Keep the existing socket/source
model and make synchronous setup failures distinct from asynchronous
connection failures.

## Contract clarified

- A valid call returns a positive `socketId` immediately after peer/source
  registration; it does not mean the TLS connection is open.
- Obtain the event source with `sockets.tcpPeerSource(socketId)` and subscribe
  to `open`, `receive`, `error`, and `close` using the existing socket event
  mechanism.
- `open` is published only after DNS/TCP connection, TLS handshake, certificate
  chain verification, peer hostname verification, and final handshake-flight
  flush have completed.
- After peer registration, asynchronous setup failures publish `error` then
  `close`; they do not publish `open`. The error object contains `transport`,
  `operation`, `category`, and `message`.
- `tls-connect` identifies DNS/TCP setup failures; `tls-handshake` identifies
  TLS handshake/verification failures. Categories currently include
  `timeout`, `io`, and `tls`.
- Invalid arguments, unavailable TLS/runtime support, or client TLS context
  creation failures (including invalid/unreadable `caFile`) fail the calling
  task synchronously because no peer has been registered. No socket events are
  emitted for a peer that was never created.
- `sockets.tcpClose(socketId)` is immediate abort/cancellation. During a
  pending handshake, it must prevent later `open` and suppress a delayed
  `error`, while publishing one `close`. It is not a graceful TLS shutdown;
  use `sockets.tcpShutdownWrite()` for the existing graceful close-notify path.

## Implementation

- No new socket type, event source, or TLS handshake native.
- Reuse the public `tls.connect`, `sockets.tcpPeerSource`, `sockets.tcpClose`,
  and `task.spawnFor` APIs.
- Document synchronous-vs-asynchronous failure boundaries and event fields.
- Add a public-API integration case covering cancellation during a stalled
  real-socket handshake, hostname-verification failure against a real TLS
  listener, and invalid CA path during context setup.

## Tests

- `bin/run_tests 'tls[20]'`
- `bin/run_tests 'tls[19-20]'`
- `bin/run_tests 'tls[14-20]'`
- `make flvm tls=0 -j2`

The full FlatL suite and platform-specific Windows build are not included unless
explicitly requested.

## Event pre-subscription race fix

The public-API test exposed a race: a fast TLS handshake/verification failure
could publish `error` and `close` between `tls.connect()` returning and the
FlatL task installing its `task.spawnFor()` subscriptions. The event broker
previously retained early `open`, `receive`, and `connection` events, but not
terminal `error`/`close` events.

The existing bounded pending socket-event queue now also retains early
`error` and `close` payloads, keyed independently by source and event name.
The first matching subscription receives the pending events once. Replayed
`close` marks the subscription source closed. The existing per-source/event
limit (256) and runtime-wide limit (4096) still bound memory; no second event
system was introduced. The runtime's publication order remains `error` then
`close`, but handlers for distinct event names are independently scheduled and
must not rely on callback execution order.

## Verification results

- `bin/run_tests 'tls[20]'`
- `bin/run_tests 'tls[14-20]' 'flvm[71,108,213]'`
- `make flvm tls=0 -j2`
- `make flvm tls=1 -j2`

All selected tests passed. The full FlatL suite and Windows build were not run.
