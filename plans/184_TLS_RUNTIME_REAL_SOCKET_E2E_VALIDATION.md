# Stage 744 — TLS Runtime Real-Socket End-to-End Validation

## Scope

Validate the already-integrated TLS server path through the real
`FlatRuntimeTcp` I/O service, rather than only testing two `FlatTlsStream`
instances exchanging Memory-BIO ciphertext directly.

## Test implementation

Added `test/cases/tls/014_runtime_socket_e2e/` and the Makefile target
`test-runtime-tls-socket-e2e`. The test creates a runtime TLS listener using a
server certificate, connects an independent OpenSSL client through a real TCP
socket, and drives the TLS handshake from the client side.

It verifies:

1. The runtime accepts the socket and completes the server handshake
   automatically; the listener connection event exposes the accepted peer
   only after TLS is ready.
2. The external client sends application data; the runtime publishes the
   exact plaintext bytes through the existing `socket/receive` event.
3. `flat_runtime_tcp_send()` accepts a server reply; the OpenSSL client reads
   the expected plaintext after TLS decryption.
4. The client sends TLS `close_notify`; the runtime publishes receive EOF.
5. `flat_runtime_tcp_shutdown_write()` sends the server's reciprocal
   `close_notify`; the client observes `SSL_ERROR_ZERO_RETURN`.

## Validation performed

- `bin/run_tests 'tls[14]' -v`: 1/1 passed.
- `bin/run_tests 'flvm[108,213]' -v`: 2/2 passed.
- Direct real-socket TLS E2E binary: 10 consecutive successful runs.

The full FlatL suite was not run.

## Boundaries

This validates the normal server-side handshake, bidirectional application
plaintext, and graceful TLS half-close over real sockets. It does not claim
forced broker-saturation stress coverage, exhaustive cancellation-race
coverage, a client-side `tls.connect()` implementation, or WSS.
