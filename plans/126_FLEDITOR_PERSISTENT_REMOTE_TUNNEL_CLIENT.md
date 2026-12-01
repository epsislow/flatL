# Plan 126 — FLEditor persistent Remote Tunnel client lifecycle

## Goal

Connect FLEditor to a configured FLT1 relay from Settings → Networking while
keeping the local Virtual Network Simulator and ordinary FlatL program runs
independent.

## Delivered in archive 517

- Added a module-lifetime Remote Tunnel runtime owner in the WASM host. It is
  separate from the one-shot runtime created by `flat_runtime_run_scheduled()`
  and from the persistent local `FlatVirtualNet` instance.
- Added narrow WASM exports for connect, bounded event polling, disconnect and
  JSON status. The runtime allocates a socket source ID and owns the browser
  WebSocket/FLT1 client until explicit disconnect or page teardown.
- Reused `FlatTunnelWsBrowserClient` and `FlatTunnelWsAdapter` for the real
  HELLO → HELLO_ACK → AUTH → AUTH_OK handshake. The UI reports Connected only
  after AUTH_OK, not merely after the browser WebSocket opens.
- Added Connect/Disconnect controls and live state, authentication, received
  application-message and PONG counters to Settings → Networking.
- Kept the auth token in tab session storage; temporary WASM token bytes are
  zeroed and freed immediately after the C connect call, and the browser client
  clears its copied token after the HELLO/AUTH exchange or terminal failure.
- Restricted the maximum FLT1 frame size to the protocol's 16-byte header plus
  1 MiB maximum payload.
- Documented that the current client authenticates and observes relay control
  traffic but does not yet map local virtual TCP/UDP sockets to tunnel channels.

## Lifecycle

1. User saves a valid endpoint and supplies a 16..256 byte token.
2. FLEditor validates/builds the URL and calls the WASM connect export.
3. WASM creates a dedicated `FlatRuntime`, allocates a socket source ID, and
   starts `FlatTunnelWsBrowserClient`.
4. A 50 ms UI poll calls the bounded client poll export. The adapter sends
   HELLO on WebSocket open, sends AUTH after HELLO_ACK, and signals Connected
   only after AUTH_OK.
5. Disconnect destroys the browser client (unsubscribing events and closing
   transport) before destroying its owning runtime.
6. Program Run/Stop and Local Simulator configuration do not own or destroy
   the Remote Tunnel runtime.

## Validation

- `make fleditor-networking-smoke`
- `make fleditor-theme-smoke`
- `make fleditor-smoke`
- `make fleditor-examples-smoke` (35 examples)
- `bin/run_tests 'flvm[155]' -v -e` (1/1)
- `bin/run_tests 'flvm[157-169]' -v -e` (13/13)
- `make -j2 all`
- `make docs`
- C syntax-only compile of `src/fleditor_wasm/flat_wasm.c` with
  `FLAT_WASM_BUILD` and WebSocket feature macros.

The combined `bin/run_tests 'flvm[155-169]'` selection also attempted #156,
but the base archive does not contain `test/cases/flvm/156_tunnel_ws_relay_manager/tunnel_ws_relay_test.c`;
that missing-source failure is unrelated to this stage. Tests #155 and #157–169
passed when run in valid groups. An Emscripten WASM build and browser-to-relay
integration test remain pending because `emcc` is not installed in the current
environment.

## Explicit boundary / next work

- No automatic reconnect or periodic heartbeat yet.
- No relay admin API integration in FLEditor.
- No TCP/UDP virtual endpoint ↔ FLT1 channel mapping yet. This is the next
  substantive networking integration stage; it must preserve the separate
  local simulator and should add real relay E2E coverage.
