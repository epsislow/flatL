# Stage 766 — WSS Registry TLS Listener and Reactor Handshake Integration

## Goal

Attach the already-tested nonblocking TLS peer transport to the WebSocket
server registry and runtime readiness callback, while keeping the public
FlatL `wss.listen()` API deferred until post-upgrade encrypted frame I/O is
complete.

## Implementation

- Added `flat_ws_server_registry_listen_tls()`. It clones the supplied
  immutable server `FlatTlsContext` into the listener record.
- Accepted peers on TLS listeners receive an independent server-role
  `FlatTlsStream` and an owning TLS `FlatWsPeerTransport`. The listener policy
  can be released independently after peer creation.
- Added `flat_runtime_ws_server_listen_tls()` as an internal host-level entry
  point using the same runtime listener lifecycle and I/O service registration
  as the existing TCP WebSocket listener.
- Added `flat_ws_server_registry_upgrade_step_io()`, which advances the TLS
  handshake on readiness, starts HTTP Upgrade only after TLS reaches OPEN, and
  drives the encrypted 101 response until its ciphertext has flushed.
- Updated the runtime peer callback to pass the actual READ/WRITE readiness
  mask and continue WRITE-only readiness while a peer is still handshaking or
  upgrading.
- Updated TLS ciphertext pending accounting to include bytes retained in the
  transport's partial socket-write buffer.
- Added `flvm#225`, a real loopback nonblocking TLS client/server handshake and
  encrypted HTTP Upgrade/101 integration test.
- Documented the internal runtime/registry boundary. No public `wss.listen()`
  native is exposed in this stage.

## Validation

- `make -B -j2 tls=1 flvm` — PASS.
- `make -B -j2 tls=0 flvm` — PASS.
- `bin/run_tests 'flvm[225]' -v -e` — PASS (1/1).
- `bin/run_tests 'flvm[077,079,086,088,222,223,224]' -v -e` — PASS (7/7).
- `bin/run_tests 'tls[019-021]' -v -e` — PASS (3/3).
- `bin/run_tests 'tls[022]' -v -e` — PASS (1/1).
- Full suite not run. Windows/MSYS2, Termux/Android and Emscripten/WASM
  builds were not run.

## Remaining work

- Drive TLS ciphertext I/O continuously after HTTP Upgrade, not only during
  handshake/Upgrade; feed decrypted bytes into the frame reader and flush
  queued frame ciphertext on WRITE readiness.
- Add TLS-aware graceful WebSocket close followed by TLS `close_notify`.
- Add runtime-level `wss.listen()` native and public FlatL examples after the
  post-upgrade path is covered end-to-end.

## Stage boundary

This stage integrates per-listener TLS policy, per-peer TLS stream creation,
nonblocking handshake progression and encrypted HTTP Upgrade response flush.
It does not claim complete WSS application-data transport or expose
`wss.listen()` yet.
