# TLS peer stream ownership

## Scope

This stage makes the accepted peer, rather than a temporary caller, the owner of
its TLS stream. It does not implement `tls.handshake()` as a FlatL native and
does not change TCP read/write behavior yet.

## Runtime TCP attachment contract

`FlatRuntimeTcp` now supports one opaque attachment per live peer:

- `flat_runtime_tcp_peer_attachment_set()` transfers ownership only on return
  `0`; return `1` means an attachment already exists; `-1` means invalid peer
  or arguments.
- `flat_runtime_tcp_peer_attachment_access()` invokes a callback while the
  TCP registry mutex protects the peer and attachment lifetime. The callback
  must not re-enter TCP runtime APIs or scheduler operations.
- The peer's attachment release callback runs exactly once from peer teardown.
- Attachments are released before the peer's listener-policy snapshot, so an
  attached TLS stream is destroyed while the peer's policy is still valid.

## TLS adapter contract

`flat_runtime_tls_peer_stream_ensure()` creates a server `FlatTlsStream` from
the accepted peer's policy snapshot and attaches it to the peer. Repeated calls
are idempotent: if another caller already installed the stream, the newly
created candidate is destroyed and the existing attachment is retained.

`flat_runtime_tls_peer_stream_access()` provides a scoped borrow. The stream
pointer must not be retained after the callback returns. The callback executes
under the TCP registry lifetime lock and may perform in-memory TLS operations,
but must not call back into runtime TCP APIs or scheduler functions.

The existing `flat_runtime_tls_peer_stream_create()` remains as a caller-owned
compatibility helper; new runtime integration should use `ensure()` and
`access()` so peer teardown controls lifetime.

## Lifecycle

- Peer close, remote close, accept failure after registration, listener/runtime
  shutdown, and runtime destruction all converge on `tcp_peer_free()`.
- `tcp_peer_free()` releases the attachment once, then the policy snapshot.
- An access racing with peer removal is serialized by the TCP registry mutex:
  it either completes while the peer is registered or sees an invalid peer.
- A duplicate ensure does not replace or destroy the already-installed stream.

## Deliberate non-goals

- No automatic handshake on accept.
- No automatic publication delay for `connection` / `open`.
- No TLS ciphertext interception in TCP read/write callbacks yet.
- No FlatL native API yet. The user handler will explicitly call
  `tls.handshake(connection)` in a later stage.
