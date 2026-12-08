# Stage 733 — TLS server handshake I/O pump

## Goal

Provide one bounded runtime-facing operation for a TLS listener's accepted-peer
handshake turn. The operation consumes the ciphertext returned by one TCP READ,
advances the existing nonblocking server handshake driver, drains generated TLS
records for the TCP WRITE queue, and reports the next readiness interest.

## API

`flat_runtime_tls_peer_handshake_io()` is an internal C runtime adapter, not a
FlatL native API. It uses the peer-owned stream and fixed bounded stream limits.
It returns `0` after TLS reaches OPEN, `1` when more I/O is needed, and `-1` on
fatal failure. A positive feed/backpressure result means the caller must retain
and retry the exact input chunk; it must not discard or duplicate those bytes.

The caller owns the socket read buffer and output buffer. The output buffer may
be appended to the existing bounded TCP ciphertext queue. The returned event
mask is recalculated after draining generated ciphertext, so a completed flush
can change the next interest from WRITE to READ.

## Scope and limitations

This stage does not yet alter `FlatRuntimeTcp`'s accept/read/write callback or
publish-gating behavior. It supplies and tests the combined handshake I/O turn
needed by that integration. It also does not yet route application `send()`
plaintext through TLS; that is a later stage. No public `tls.handshake()` API is
introduced.

## Validation

The automatic server-handshake test now exercises the combined I/O pump for the
client/server ciphertext exchange and verifies both sides reach OPEN.
