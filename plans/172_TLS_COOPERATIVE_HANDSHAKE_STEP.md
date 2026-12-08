# Stage 728 — TLS Cooperative Handshake Step Primitives

## Scope

This stage adds nonblocking handshake-step and ciphertext feed/drain operations
for a TLS stream attached to an accepted FlatRuntimeTcp peer. It deliberately
does not register `tls.handshake()` as a FlatL native yet.

## API

- `flat_runtime_tls_peer_handshake_step(runtime, socket_id)` advances the
  attached server-side stream once and returns `FLAT_TLS_DONE`,
  `FLAT_TLS_WANT_IO`, or `FLAT_TLS_ERROR`.
- `flat_runtime_tls_peer_cipher_feed(...)` supplies received TCP ciphertext.
- `flat_runtime_tls_peer_cipher_drain(...)` extracts encrypted output for the
  existing bounded TCP send queue.
- `flat_runtime_tls_peer_stream_state(...)` reports the attached stream state.

All operations borrow the peer-owned stream through the existing attachment
access callback. They do not retain stream pointers or re-enter TCP APIs from
inside the attachment callback.

## Important scheduler boundary

`FLAT_TLS_WANT_IO` is a nonblocking result, not a scheduler wait. The current
`FlatTaskNativeBridge` exposes yield/retry for resources that already have a
runtime waiter, but it does not yet expose a TCP peer I/O waiter that can wake
this exact task on read/write readiness. Therefore this stage does not claim
that `tls.handshake(connection)` can suspend and resume cooperatively, and it
does not register a user-visible native prematurely.

The next implementation step must add a cancellable, peer-scoped I/O wait/wakeup
path integrated with the existing TCP event/read/write lifecycle. The native
can then retain its instruction through `retry_requested`, yield while waiting,
and return normally only when the handshake reaches DONE or ERROR.

## Tests

`test/cases/tls/009_peer_handshake_step` exercises the runtime adapter using a
mock peer attachment. It verifies a server handshake step returns WANT_IO
without blocking, client hello ciphertext can be fed, and server handshake
ciphertext can be drained. Existing TLS tests remain unchanged.
