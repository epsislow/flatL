# Stage 723 — TLS runtime listener policy adapter

## Scope

Expose a typed TLS entry point for creating a `FlatRuntimeTcp` listener while
keeping OpenSSL-specific ownership out of the generic TCP registry. This stage
only establishes immutable server-policy ownership; it does not yet make
accepted peers perform a TLS handshake or encrypt/decrypt application data.

## API

`flat_runtime_tls_listen(...)` is declared in `include/flat_runtime_tls.h` and
implemented in `src/tls/flat_runtime_tls_listener.c`.

- The caller supplies an existing immutable `FlatTlsContext`.
- The adapter clones the context before asking `flat_runtime_tcp_listen_with_policy`
  to create the listener.
- On success, the runtime listener owns the clone; the caller retains and may
  release its original handle immediately.
- If listener creation fails, the adapter releases the clone because ownership
  was not transferred.
- The generic TCP layer remains unaware of OpenSSL and continues to own/release
  the opaque policy through its existing callback contract.

## Lifecycle

The existing runtime listener implementation installs the opaque policy before
registering the descriptor with the I/O service. Its stop and runtime teardown
paths invoke the release callback. This stage does not change those paths.

## Validation

`test/cases/tls/006_runtime_listener_policy` verifies independent handle
ownership and the failure path where the generic listener rejects the transfer.
The existing TLS foundation, stream, bridge, loopback and context-ownership
tests are also rerun.

## Explicit non-goals

- No per-peer `FlatTlsStream` allocation yet.
- No TLS handshake state in `TcpPeer`.
- No change to connection/open event publication.
- No ciphertext/plaintext interception in TCP read/write paths.
- No new FlatL language-level `tls.*` API.

These are the next runtime integration stages; a listener created through this
adapter still accepts raw TCP connections until those stages are completed.
