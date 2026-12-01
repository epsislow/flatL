# FLEditor Remote TCP WASM Bridge Integration

## Goal

Connect the existing FLT1 browser client and the tested `FlatTunnelRuntimeTcpClient`
bridge to the TCP adapter owned by each short-lived FlatL program runtime. Keep
the WebSocket/FLT1 session persistent across program runs and keep the local
Virtual Network Simulator independent from Remote Tunnel.

## Implemented in archive 522

- Add WASM-only runtime TCP bridge lifecycle hooks. `flat_runtime_run_scheduled()`
  invokes the attach hook after the per-run `FlatRuntimeVirtualTcp` adapter is
  created, and invokes detach before runtime destruction.
- Allow the per-run TCP adapter to exist for a remote-only configuration. The
  hidden backing virtual network is not selected when the local simulator or
  local TCP is disabled; the route callback rejects unavailable local routes.
- Create a per-run `FlatTunnelRuntimeTcpClient` bound to the execution runtime.
  The client sends FLT1 messages through the persistent
  `flat_tunnel_ws_browser_client_send()` API.
- Forward authenticated application messages from the browser client's
  `on_message` callback to `flat_tunnel_runtime_tcp_client_message()`.
- Start the bridge's aggregate receive window only after AUTH_OK. If the relay
  authenticates before a program starts, the bridge starts when the run attaches;
  if authentication completes during a run, the `on_ready` callback starts it.
- Synchronize persisted TCP route rules, default transport, local/remote
  availability and Strict/Local/Remote open-time fallback into bounded native
  WASM-owned route state before each program run.
- Apply exact case-insensitive Host matching and inclusive port ranges in the
  runtime route callback. Local and remote availability are checked
  independently; unavailable routes are rejected unless the configured
  connection-open fallback can select the other available transport.
- Close relay-side channel IDs when a program runtime ends while leaving the
  persistent WebSocket session connected for the next run.
- Fail active remote TCP peers when the persistent tunnel disconnects. The
  bridge suppresses outbound close messages while handling transport failure,
  avoiding re-entry into the WebSocket adapter from its own callbacks.
- If a bounded receive queue rejects a borrowed FLT1 frame, request WebSocket
  closure after the current adapter callback returns. The implementation fails
  closed rather than silently dropping the frame.

## Runtime boundaries

- The browser WebSocket client and its runtime remain module-lifetime objects.
- The TCP bridge and its `FlatRuntimeVirtualTcp` pointer are per program run.
- Stopping a program closes its relay-side channels, not the persistent tunnel.
- Disconnecting Remote Tunnel fails active remote peers but does not disable or
  mutate the local virtual network.
- UDP routing is not attached by this stage; UDP remains a later integration.

## Tests and validation

- `flvm#171` additionally verifies that transport loss fails active peers and
  publishes both socket error and close events without leaving channel state.
- `fleditor#1` verifies that the settings controller synchronizes TCP route
  rules and the policy into native WASM exports and that the browser client is
  wired to the per-run bridge lifecycle.
- Native `make -j2 all` passes.
- `bin/run_tests flvm[171] -e -v` passes.
- `bin/run_tests fleditor[1] -e -v` passes.
- A full Emscripten/WASM link and browser-to-real-relay E2E still require an
  Emscripten toolchain and a live relay/destination environment; those are not
  claimed by this stage.

## Remaining work

1. Run a full Emscripten build and browser E2E against a real relay and TCP echo
   destination, including reconnect/disconnect during active traffic.
2. Add explicit observability for active remote TCP channels, bytes, queued
   receive data and flow-control windows in FLEditor.
3. Implement the corresponding UDP runtime bridge and route-policy integration.
