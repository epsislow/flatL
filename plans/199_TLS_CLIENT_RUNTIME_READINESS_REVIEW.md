# Stage 759 — TLS Client Runtime Readiness Review

## Goal

Audit the completed public `tls.connect()` path before expanding TLS features.
The review covers ownership and cleanup, certificate-chain and hostname
verification, SNI, DNS/address fallback, one end-to-end deadline, cancellation,
event ordering, graceful TLS shutdown, raw TCP compatibility, and build modes.
No new public TLS API or transport feature is introduced.

## Findings and changes

- Source review confirmed that client contexts use peer verification with either
  the configured PEM CA file or OpenSSL default trust paths; the expected peer
  hostname is applied for SNI and certificate hostname verification.
- The TLS stream retains its OpenSSL context through the SSL object; runtime
  attachment ownership transfers only after successful peer registration and
  is released on failed setup or peer teardown.
- The runtime uses the existing TCP peer/source handles, preserves one deadline
  across DNS, candidate connection attempts and handshake, and publishes
  `open` only after verification and final handshake ciphertext flush.
- Cancellation during connect/handshake and failure publication (`error` then
  `close`, without a later `open`) are covered by the public lifecycle tests.
- Graceful write-side shutdown sends TLS `close_notify`; abrupt TCP EOF without
  an authenticated close notification is rejected by the TLS shutdown tests.
- Fixed a standalone-test link defect: listener-policy unit tests compiled
  `flat_runtime_tls_listener.c` without the TCP attachment-connect symbol that
  the same translation unit references. Added a test-only stub used by the
  focused listener/peer-stream targets; production runtime code is unchanged.
- Updated the Phase I sync plan to use the Archive 758 public names
  `sync.atSwap` and `sync.atSwapIf` rather than the superseded names.

## Validation

- `make flvm tls=0 -j2` — PASS.
- `make flvm tls=1 -j2` — PASS.
- `make -j2` — PASS.
- `make docs` — PASS (85 sections).
- `bin/run_tests 'tls[1-21]' -v -e` — 10/10 registered TLS cases PASS.
- Direct focused Make targets for TLS foundation, stream, TCP bridge, real
  loopback, context ownership, peer-stream ownership, peer-handshake readiness,
  automatic server handshake, publication barrier, application records and
  shutdown — all PASS.
- `bin/run_tests 'tls[14-21]' -v -e` — 8/8 PASS.

## Platform boundary

Linux native TLS-enabled and TLS-disabled builds were checked in this
workspace. Windows/MSYS2, Termux/Android and a real Emscripten/WASM build were
not available here and are not claimed. The WASM path remains TLS-disabled and
uses its existing browser transport; no TLS API is added to WASM.

## Non-goals

- No public `tls.listen()` or `wss.*` API in this stage.
- No public `tls.handshake()` API.
- No automatic reconnect inside the TLS runtime.
- No DTLS or UDP changes.
- No changes to plain `sockets.tcpListen()` / `sockets.tcpConnect()` behavior.

## Next

With the TLS client readiness review complete, choose the next TLS feature
stage separately; server-side public configuration and secure WebSocket APIs
remain distinct follow-on work, not implicit additions to `tls.connect()`.
