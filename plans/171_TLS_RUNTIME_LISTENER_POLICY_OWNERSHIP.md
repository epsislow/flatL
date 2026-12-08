# 171 — TLS Runtime Listener Policy Ownership

## Stage 722

This stage adds the atomic ownership boundary needed before TLS can be attached
safely to `FlatRuntimeTcp` listeners. It does **not** yet perform TLS handshakes
or transform peer reads/writes; accepted peers still follow the raw TCP path.

### API

`flat_runtime_tcp_listen_with_policy()` accepts an opaque immutable policy and
a release callback. The caller prepares an independently owned policy handle
(for TLS, a `flat_tls_context_clone()` result) and transfers it to the runtime
only when the listen call succeeds.

- The listener stores the policy before its descriptor is registered with the
  `FlatIoService`, so an accept callback cannot observe a partially initialized
  listener.
- On success, the runtime owns the policy and invokes the release callback
  exactly once when the listener is stopped or the runtime is destroyed.
- On failure, ownership remains with the caller; the runtime does not invoke
  the release callback.
- The existing `flat_runtime_tcp_listen()` remains a wrapper with no policy and
  preserves raw TCP behavior.
- Stopping a listener releases its policy immediately; stopping acceptance does
  not close already accepted peers.

The policy is deliberately opaque in the TCP implementation. This avoids
introducing an OpenSSL link dependency into every core runtime build. A TLS
caller supplies the TLS-context release callback from the TLS module.

### Not included

- No TLS handshake state on accepted peers.
- No deferral of `connection`/`open` events.
- No TLS decryption/encryption in the TCP read/write path.
- No public FlatL `tls.*` API.

These are the next integration increments and must use the existing TCP I/O
service, bounded queues and socket event delivery path.

### Validation

`flvm#213` now verifies policy ownership transfer and exactly-once release on
listener stop, as well as runtime cancellation of ordinary TCP and UDP
resources. Focused raw TCP regressions and the standalone TLS foundation,
stream, bridge, loopback and context-ownership tests remain green.
