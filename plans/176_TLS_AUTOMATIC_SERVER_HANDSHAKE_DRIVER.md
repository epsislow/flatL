# Stage 731 — Automatic TLS server handshake driver

## Decision carried forward

TLS is selected by a distinct API (`tls.listen` / `tls.connect`), not by flags
on the raw TCP APIs. The handshake is an internal runtime operation; no public
`tls.handshake()` native is introduced. The application receives a connection
only after the secure transport is established. WebSocket security will later
be exposed as `wss`; UDP remains independent (DTLS deferred).

## Implementation in this stage

- Add `flat_runtime_tls_peer_handshake_drive()` as the internal server-side
  handshake coordinator.
- It ensures the peer-owned TLS stream exists, advances one nonblocking TLS
  pump step, and returns the precise next readiness interest.
- Return contract: `0` = TLS OPEN, `1` = wait for the reported READ/WRITE event,
  `-1` = invalid peer or TLS failure.
- It does not expose a handshake operation to FlatL and does not invoke the
  scheduler while the peer attachment lock is held.
- Add a focused client/server record-exchange test proving the driver reaches
  OPEN through feed/drain steps without a public handshake call.

## Explicit scope boundary

This is the internal handshake driver primitive, not yet the complete
`tls.listen()` accept-path integration. The TCP callback still publishes raw
`connection` / `open` events and its read/write path is not yet encrypting or
 decrypting application traffic. The next stage must integrate the driver into
`FlatRuntimeTcp` and gate event publication; the following data-path stage must
route ciphertext and plaintext through the bounded queues before `tls.listen`
can be considered usable end-to-end.

## Validation

Run `make test-tls-auto-server-handshake` and the existing focused TLS tests.
Do not run the full project suite.
