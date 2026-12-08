# Stage 734 — TLS accept event publication gate

## Goal

A policy-protected TCP accept must not become visible to FlatL application code
before its transport setup is complete. For TLS, this means `connection` on
the listener source and `open` on the peer source must be delayed until the TLS
handshake reaches `FLAT_TLS_STATE_OPEN`.

## Changes

- `TcpPeer` now retains the accepted remote/local addresses and an
  `events_published` guard.
- The accept path preserves the existing immediate `connection` + `open`
  behavior for ordinary TCP peers.
- Peers accepted by a listener with an immutable transport policy are registered
  with the I/O service but their application events are withheld.
- Added `flat_runtime_tcp_peer_publish_ready()`. It publishes the original
  connection metadata followed by `open`, exactly once, for a live policy peer.
- Added `flat_runtime_tls_peer_publish_ready()`, an adapter that first checks
  the peer TLS stream state is `FLAT_TLS_STATE_OPEN` and only then requests
  publication.
- The runtime adapter is kept in `src/tls/flat_runtime_tls_runtime.c` so the
  standalone TLS policy/stream tests can continue to compile their focused
  source set without linking the full TCP runtime.

## Contract

- Raw TCP behavior is unchanged.
- A policy peer is not application-visible until the transport adapter marks it
  ready.
- Publication is guarded against duplicate calls.
- The adapter rejects publication while TLS is not OPEN.

## Deliberate limitation

This stage adds the accept publication gate; it does not yet drive the TLS
handshake from `tcp_io_callback`, route application sends through TLS, or
integrate TLS ciphertext with the TCP output queue. Until that next integration
exists, a TLS-policy accepted peer remains unpublished. `tls.listen()` is not
considered fully operational at this stage.

## Validation

- `src/common/flat_runtime_tcp.c` compiles with `-Wall -Wextra`.
- `src/tls/flat_runtime_tls_runtime.c` compiles with `-Wall -Wextra`.
- All 11 existing TLS test targets pass.
- The complete FlatL test suite was not run.
