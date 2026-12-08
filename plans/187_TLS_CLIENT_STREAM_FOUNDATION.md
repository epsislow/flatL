# 187 – TLS Client Stream Foundation

## Scope

Add an explicit client-role stream constructor that requires the expected peer
hostname. The hostname is passed to the TLS engine for SNI and, when verification
is enabled by the client context, certificate hostname verification.

## API

`flat_tls_client_stream_create(context, peer_hostname, plaintext_limit, ciphertext_limit)`

The constructor only creates the bounded stream. It does not block, connect a
socket, or expose a public handshake function. The caller advances the existing
nonblocking stream state machine with `flat_tls_stream_pump()`.

## Validation

The application-record test performs a verified client/server handshake against
the test certificate for `localhost`, exercises bidirectional plaintext records,
and verifies that the same trusted certificate is rejected for
`wrong-host.invalid`.

## Not included

- Runtime-managed `tls.connect()`.
- DNS resolution and TCP connect integration for TLS peers.
- Client `open` event gating in `FlatRuntimeTcp`.

These remain the next runtime integration work; raw `sockets.tcpConnect()` is
unchanged.
