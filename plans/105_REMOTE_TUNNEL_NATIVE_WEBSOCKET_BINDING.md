# 105 — Native Remote Tunnel WebSocket Binding

## Goal

Bind the transport-independent FLT1 client and gateway adapters to the existing
native WebSocket client and accepted-peer transport APIs, without changing the
local virtual TCP/UDP simulator or the native socket backend.

## Scope

- Add an owning native client wrapper around `flat_ws_connect/send/receive/close`.
- Drive `FlatTunnelWsAdapter` from one serialized polling loop.
- Handle WebSocket PING/PONG/CLOSE independently of FLT1 PING/PONG.
- Add a per-upgraded-peer native gateway wrapper around
  `flat_ws_server_peer_receive/send/close` and `FlatTunnelWsGateway`.
- Preserve application callback context and bound incoming frame sizes.
- Add a real native loopback upgraded-peer handshake and operation test; also
  exercise the libcurl-backed native client when `ws`/`wss` are available.
- Keep native-only transport code out of the WASM source graph.

## Acceptance criteria

- Client sends HELLO and completes HELLO_ACK/AUTH/AUTH_OK before operation
  sends are accepted.
- Gateway wrapper owns exactly one upgraded peer descriptor and closes it once.
- Client and gateway methods are serialized; callback context is preserved.
- WebSocket control frames are not confused with FLT1 control messages.
- The loopback test always exercises the native gateway peer over a real local
  WebSocket connection. It also exercises the libcurl-backed native client when
  `ws` and `wss` are supported, and reports an explicit skip otherwise.
- Existing Local Simulator, native TCP/UDP and browser build paths remain
  unchanged.

## Deferred

Browser client binding, relay listener/peer manager, destination authorization,
TCP/UDP forwarding, WINDOW_UPDATE credit accounting, reconnect and heartbeat
timers, relay executable/CLI/configuration and FLEditor tunnel controls.
