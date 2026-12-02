# 131 — FLEditor Remote TCP send diagnostics

## Goal

Make failures in the WASM Remote TCP send path diagnosable from FLEditor without requiring a native debugger or separate Termux logs.

## Changes

- Track the most recent `tcpSend` outcome in `FlatTunnelRuntimeTcpClient`.
- Distinguish missing channel, invalid/closed channel, channel/session credit backpressure, WebSocket queue backpressure, FLT1 send callback failure, and successful queueing.
- Include the diagnostic in `flat_wasm_tunnel_status_json()` as `tcp_debug`.
- Display the diagnostic in the existing Remote Tunnel status area in Networking settings.
- Keep the persistent WebSocket state independent from the per-execution TCP diagnostic.

## Validation

- FLVM test #171 checks that a successful send updates the diagnostic.
- `test/fleditor/networking_smoke.mjs` checks that the diagnostic is exported and rendered.
- `test/fleditor/examples_smoke.mjs` verifies the FLEditor example catalogue remains valid.

## Not yet proven

This instrumentation does not claim that the Android/WASM Remote TCP echo scenario is fixed. The next device run must capture `tcp_debug` immediately after the reproduction. The resulting reason will determine the next code change.
