# Stage 725 — Accepted-peer TLS policy snapshots

## Goal

Make listener transport policy lifetime independent from listener lifetime for
already accepted peers. This is required before an explicit handler-side
`tls.handshake(connection)` can safely retrieve the TLS server context.

## Implementation

- A policy listener supplies both `clone_policy` and `release_policy` callbacks.
- At accept time, `FlatRuntimeTcp` clones the listener policy into the new
  `TcpPeer` before publishing `connection` or `open`.
- If cloning fails, the accepted descriptor is closed and no peer events are
  published for that peer.
- The peer owns its clone and releases it through its own lifecycle, including
  close, accept-publication failure, runtime cancellation, and destruction.
- `flat_runtime_tcp_peer_policy_clone()` returns a further independent clone
  to a native caller. Return values: `0` clone returned, `1` peer has no policy,
  `-1` invalid peer or clone failure. The caller invokes the returned release
  callback exactly once.
- Listener stop may release the listener's policy without invalidating clones
  owned by accepted peers.

## Compatibility

Raw TCP listeners have no policy and behave as before. Policy listeners must
now provide clone and release callbacks. Existing TCP event ordering and
`task.spawnFor` handler result semantics are unchanged.

## Scope boundary

This stage does not implement a FlatL `tls.handshake()` native, TLS stream
creation for a peer, task suspension/resumption, or TLS encryption/decryption
inside the TCP read/write path. It supplies the per-peer ownership boundary
needed by that work. The explicit handshake remains in the connection handler;
`FlatRuntimeTcp` does not handshake automatically.

## Validation

- TLS listener adapter verifies independent context clone and failure cleanup.
- TLS context ownership, foundation, stream, bridge, and loopback tests pass.
- Runtime transport cancellation test #213 passes with the new policy clone
  callback contract.
- `src/common/flat_runtime_tcp.c` and `src/tls/flat_runtime_tls_listener.c`
  compile independently with warnings enabled.
