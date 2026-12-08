# Archive 721 — TLS Context Ownership Primitive

## Scope

This stage adds an independently owned handle for an immutable TLS policy. It is a prerequisite for the atomic TLS-listener API: a listener can retain its own server-policy handle before poller registration, while the caller may release its configuration handle without invalidating accepted-peer handshakes.

## Implementation

- `flat_tls_context_clone()` creates a new `FlatTlsContext` wrapper and increments the OpenSSL `SSL_CTX` reference count.
- Each wrapper is released independently with `flat_tls_context_destroy()`.
- A failed wrapper allocation rolls back the OpenSSL reference increment.
- Existing connection creation continues to use `SSL_new()`, which independently retains the underlying `SSL_CTX` for the lifetime of the SSL connection.
- No listener API or `FlatRuntimeTcp` behavior is changed in this stage.

## Validation

`test-tls-context-ownership` creates a server policy, clones it, destroys the original handle, then creates and destroys a server TLS connection using the retained handle. This exercises the ownership boundary needed by the next runtime-listener stage.

This stage does not claim TLS runtime integration. The next stage can now transfer/retain a listener-owned context without depending on the lifetime of the caller's wrapper.
