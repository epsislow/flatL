# 133 — FLEditor Remote UDP WASM bridge

## Goal

Connect FlatL's existing per-run virtual UDP sockets to the persistent FLEditor FLT1 WebSocket session, while preserving the local virtual-network simulator and independent TCP/UDP route preferences.

## Implemented in this stage

- Added remote route/send/close/event-consumed hooks to `FlatRuntimeVirtualUdp`.
- Added `FlatTunnelRuntimeUdpClient`: lazy UDP_BIND per FlatL UDP socket, bounded outbound datagram queues, UDP_BOUND handling, UDP_DATAGRAM send/receive, bounded inbound retention under runtime event-queue backpressure, and UDP_CLOSE on socket close.
- Added WASM runtime attach/detach hooks so each one-shot FlatL run gets its own UDP client bound to the persistent authenticated tunnel session.
- Added independent UDP default policy and exact host/port route exports; FLEditor settings now synchronizes its existing UDP preferences to WASM.
- Added a Remote UDP echo example and a headless E2E runner using the actual FLEditor WASM and WebSocket bridge plus a real Node UDP server.

## Validation still required

- Build with `make fleditor-wasm` (requires Emscripten).
- Run `bin/run_tests remote_tunnel_wasm --categ=integ_nat -v -e` on Termux/Node 22+ and verify both TCP and UDP cases.
- Repeat UDP E2E to check datagram delivery and cleanup stability.
- Added `flvm#172` to validate the runtime UDP client receive-queue backpressure and lifecycle contract; see Plan 134.
- Run `bin/run_tests --categ=integ_nat -v -e` and the complete suite.

No browser UI automation is used; Node drives the actual WASM module and production bridge.
