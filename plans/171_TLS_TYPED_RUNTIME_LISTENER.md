# Stage 723 — Typed TLS Runtime Listener

`flat_runtime_tls_listen()` is an OpenSSL-specific adapter over the generic
`flat_runtime_tcp_listen_with_policy()` ownership boundary. It clones the
caller's immutable `FlatTlsContext`; the runtime owns that clone only when
listener creation succeeds. On failure, the adapter destroys it. The caller
retains and may independently destroy its original context handle.

The generic TCP runtime remains OpenSSL-agnostic. The policy is installed
before I/O registration by the existing listener implementation.

**Security boundary:** this stage does not yet create TLS streams for accepted
peers, perform handshakes, or encrypt/decrypt TCP data. Accepted peers still
follow the raw TCP path. Do not treat this listener as secure until those
stages are complete.

Validate with `make test-tls-runtime-listener TEST_BIN=/tmp/tls-runtime-listener`.
