# Plan 116 — Remote Tunnel relay inbound backpressure

## Scope

Preserve inbound FLT1 `TCP_DATA` messages when the TCP bridge reports bounded
backpressure. Pause processing subsequent WebSocket frames and resume only
after the retained message is accepted.

## Delivered

- Added `FlatTunnelGatewayOnMessageResult` and optional
  `FlatTunnelWsGatewayCallbacks.on_message_result`; legacy void callbacks remain
  supported.
- Added `FLAT_TUNNEL_WS_RECEIVE_BACKPRESSURE` (`-2`). Gateway receive returns
  this result without failing the authenticated session.
- Native upgraded-peer binding and relay bridge dispatch propagate `-2` instead
  of failing the gateway/session or closing the TCP channel.
- The native peer wrapper also retains and retries the exact message across
  `flat_tunnel_ws_native_peer_poll()` calls.
- Relay retains one complete WebSocket message per peer, including opcode and
  exact payload bytes, and does not process later frames while it is pending.
- Relay polls the bridge before retrying pending inbound messages so freed
  destination capacity can be used immediately.
- Pending allocations are released on peer teardown.
- FIFO ordering is preserved; no unbounded inbound queue is introduced.

## Validation

- `make -j2 all`
- `bin/run_tests 'flvm[141-162]' -v -e`
- `flvm#153`: gateway callback backpressure and exact-message retry.
- `flvm#156`: real WebSocket-to-loopback-TCP saturation/retry/byte-exact test.

## Remaining work

- `WINDOW_UPDATE` and explicit per-channel credit accounting remain separate
  work; this stage provides bounded local pause/retry, not protocol-level flow
  control.
