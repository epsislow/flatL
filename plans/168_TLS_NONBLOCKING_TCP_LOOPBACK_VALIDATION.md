# Stage 719 — TLS nonblocking TCP loopback validation

## Scope

This stage validates the TLS engine and callback bridge over actual nonblocking
TCP sockets created by `FlatTcpTransport`. It does not yet modify
`FlatRuntimeTcp`, the FlatL `sockets` native API, listener event publication,
or task scheduling.

## Behavior covered

- A real loopback TCP client and server are created through `flat_tcp_transport`.
- Both endpoints use the existing TLS Memory-BIO stream and bounded TCP bridge.
- TLS handshake progresses by repeated nonblocking pump/read/write operations.
- Client-to-server and server-to-client plaintext exchanges are verified.
- Ciphertext is carried only by the TCP transport; application callbacks receive
  the exact plaintext payloads.
- The test uses bounded queues and fails on unexpected backpressure or transport
  errors rather than silently dropping bytes.

## Why runtime integration remains separate

`FlatRuntimeTcp` currently publishes `connection` and `open` immediately after
accept/connect and publishes raw TCP receive bytes directly. Correct TLS
integration must defer those events until handshake completion, preserve receive
queue WAIT/backpressure behavior, encrypt application sends without changing the
all-or-nothing `tcpSend` contract, and handle peer/listener/context lifetime under
runtime cancellation. This stage establishes a real TCP-level test before those
runtime semantics are changed.

## Validation

Run:

```sh
make test-tls-foundation TEST_BIN=/tmp/flatl_tls_foundation
make test-tls-stream TEST_BIN=/tmp/flatl_tls_stream
make test-tls-tcp-bridge TEST_BIN=/tmp/flatl_tls_tcp_bridge
make test-tls-tcp-loopback TEST_BIN=/tmp/flatl_tls_tcp_loopback
```
