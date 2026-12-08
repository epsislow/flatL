# Stage 757 — Public TLS Client Examples & Integration Completion

## Baseline

`flatL-flvm-task-channel-stage756-fleditor-wasm-fix2.zip`, including the
confirmed FLEditor WASM link fix. No earlier Stage 756 archive is used as the
source for this stage.

## Scope

- Retain the public API contract:
  `tls.connect(host, port, timeoutMs?, peerHostname?, caFile?)`.
- Provide a system-trust-store client example.
- Provide a private-CA client example using a filesystem path, not a
  `filePointer` identifier.
- Provide an application-managed reconnect example that creates a new socket
  and source on each attempt.
- Document timeout/error handling, event subscription, cancellation, and
  graceful write-side shutdown using the existing socket API.
- Add a focused test-harness case that compiles each example.
- Preserve the Stage 756 WebAssembly-specific `tls.disabled` registration
  handler and Makefile source configuration.

## Non-goals

- No automatic reconnect inside the TLS runtime.
- No new socket/source identifier types.
- No public `tls.handshake()` API.
- No change to TCP plain-socket behavior.
- No claim of a Windows build unless a Windows toolchain build is actually run.

## Validation

- Compile all three examples using `bin/flc`.
- Run targeted TLS tests 19–21 and selected TLS runtime regressions.
- Run native TLS-enabled and TLS-disabled build checks where supported.
- Inspect the Windows-specific and WASM-specific changes for accidental edits.
