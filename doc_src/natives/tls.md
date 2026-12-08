# TLS

## Current implementation status

The TLS work is currently an internal native C foundation, not yet a public
FlatL native module. HTTPS in `http` remains independent and unchanged.

### TLS engine

`flat_tls.h` / `src/tls/flat_tls.c` provide OpenSSL contexts and a TLS
connection backed by Memory BIOs. The engine does not create sockets, threads,
or perform blocking network I/O. It exposes handshake, ciphertext feed/drain,
plaintext read/write, state, negotiated version, cipher, and error accessors.

### Bounded stream adapter

`flat_tls_stream.h` / `src/tls/flat_tls_stream.c` add a bounded adapter suitable
for integration with the existing TCP event loop:

- TCP receive chunks can be fed as arbitrary fragments; TLS record boundaries
  are handled by OpenSSL.
- `flat_tls_stream_pump()` advances handshake/decryption without waiting for
  network I/O.
- `flat_tls_stream_write()` encrypts plaintext and reports bounded-output
  backpressure with `FLAT_TLS_WANT_IO`.
- `flat_tls_stream_drain()` exposes ciphertext for the existing TCP send queue.
- `flat_tls_stream_read()` exposes decrypted application bytes.

The adapter bounds both queued plaintext and ciphertext, including encrypted
input waiting in the TLS engine. `flat_tls_stream_feed()` returns `1` when its
bounded encrypted-input budget is full; the caller must retain that TCP chunk
and retry after pumping. The caller must also pause TCP reads when plaintext
capacity is exhausted and resume pumping after draining either queue. The
adapter owns no TCP socket and is not yet attached to `FlatRuntimeTcp`.

## Design constraints

- TLS is layered over the existing TCP transport; it must not create a second
  socket abstraction.
- Handshake and record processing are cooperative and nonblocking.
- TCP event callbacks remain responsible for bounded queues, backpressure,
  event publication, and socket lifetime.
- Application `receive` events must contain plaintext only after runtime
  integration is complete.
- Server-side accepted connections must be configured for TLS before raw
  application bytes can be published; the runtime integration must therefore
  attach TLS policy at listener creation, not race after the connection event.
- TLS contexts must outlive all connections created from them.

## Tests

- `make test-tls-foundation TEST_BIN=/tmp/flatl_tls_foundation`
- `make test-tls-stream TEST_BIN=/tmp/flatl_tls_stream`

The stream test exchanges the handshake in tiny fragments and verifies a
plaintext round trip through encrypted TCP-style byte chunks.

## Not implemented yet

The public `tls.client()` / `tls.server()` native APIs, listener-level TLS
configuration, automatic per-peer TLS ownership, event-loop integration,
TLS close-notify, and platform-specific OpenSSL packaging remain future work.


### Accepted-peer policy ownership (stage 725)

The runtime now snapshots an independent clone of a listener transport policy
for each accepted peer. Stopping the listener can release its own context
without invalidating policy associated with already accepted peers. Internal C
callers can request another owned clone with
`flat_runtime_tcp_peer_policy_clone()` and must release it using the returned
release callback. A return value of `1` means the peer has no transport policy;
`0` means a clone was returned; `-1` means invalid peer or clone failure.

This is ownership groundwork only. It does not yet create a `FlatTlsStream`
for the peer, implement a FlatL `tls.handshake()` native, suspend/resume a
handler task, or encrypt/decrypt the runtime TCP data path. The explicit
connection-handler handshake contract from stage 724 remains the target.

### Cooperative handshake readiness (internal C API)

The runtime-owned peer adapter exposes
`flat_runtime_tls_peer_handshake_events()`. After each handshake step it
returns `FLAT_IO_EVENT_WRITE` while the stream has outgoing ciphertext queued,
then `FLAT_IO_EVENT_READ` once that ciphertext has been drained and the peer
response is needed. It returns `0` when the handshake reaches OPEN and `-1` for
an invalid or failed stream. The caller must invoke `tcp_wait_io` only after
this function returns, outside the TCP peer attachment callback/registry lock.

This is scheduler-integration groundwork, not a public FlatL native yet. The
runtime still does not feed accepted-peer TCP receive bytes into TLS or route
TLS ciphertext into the TCP output queue automatically.
