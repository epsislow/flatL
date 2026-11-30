# 106 — Remote Tunnel Browser WebSocket Binding

## Goal

Connect the existing browser WebSocket event client to the transport-neutral
FLT1 client adapter without entering the VM from browser callbacks or changing
the local virtual network.

## Delivered

- Owning `FlatTunnelWsBrowserClient` wrapper.
- Runtime event subscriptions for socket open/receive/close/error.
- Serialized event pump that starts HELLO on open and feeds binary messages to
  the FLT1 adapter.
- Adapter-backed binary send, operation send, heartbeat and close APIs.
- Bounded token copy with secure clearing after handshake start and on terminal
  paths.
- Host-side deterministic test for HELLO, HELLO_ACK, AUTH, AUTH_OK, PING/PONG
  and close.
- Browser-only source integration in `Makefile.wasm` (`http=1`).

## Acceptance criteria

- No browser callback enters the FlatL VM directly.
- All adapter calls are serialized through the explicit `poll()` event pump.
- Text WebSocket messages are rejected as FLT1 frames.
- Application callbacks retain their original context.
- Browser transport, subscriptions and event pools are released on destroy.
- Native build graph and local virtual TCP/UDP simulator remain unchanged.

## Remaining

- Run a real Emscripten build and the new binding against a browser WebSocket
  server; host-side fake-transport tests are not a substitute for this.
- Add FLEditor Connect/Disconnect and remote status/settings UI.
- Add relay peer manager, authorization policy and destination allowlists.
- Implement TCP/UDP forwarding and WINDOW_UPDATE flow control.
- Add reconnect and heartbeat scheduling.
