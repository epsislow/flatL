# Remote Tunnel relay inbound backpressure

Archive 506 adds lossless inbound backpressure between the native WebSocket
relay and the TCP bridge. A full bridge input buffer no longer forces the relay
to close the affected TCP channel or discard an already-consumed WebSocket
message.

## Gateway callback contract

`FlatTunnelWsGatewayCallbacks` now supports the optional result-bearing
`on_message_result` callback. When configured, it takes precedence over the
legacy `on_message` callback. Return values are:

- `0`: the application accepted the message.
- `FLAT_TUNNEL_WS_RECEIVE_BACKPRESSURE` (`-2`): the application did not accept
  the message yet; `flat_tunnel_ws_gateway_receive()` returns the same value
  and keeps the authenticated session active. The caller must retry the exact
  same complete WebSocket message.
- Any other nonzero result: the gateway fails the message/session.

The legacy void callback remains source-compatible and is used when
`on_message_result` is not configured.

## Relay pause and retry

The relay callback returns receive backpressure when
`flat_tunnel_tcp_bridge_message()` returns `-2` for `TCP_DATA`. The relay then:

1. Copies the complete WebSocket message payload, length and opcode into the
   peer slot.
2. Stops consuming further WebSocket events for that peer. Bytes already read
   into the fixed receive buffer remain untouched.
3. On the next poll, drives the TCP bridge first so destination writes can free
   bounded forwarding capacity.
4. Retries the retained message. If the bridge is still full, the message
   remains pending and no later frame is processed.
5. After acceptance, releases the retained copy and resumes parsing the
   remaining buffered bytes in FIFO order.

There is at most one retained complete message per peer. Memory remains bounded
by the configured maximum WebSocket frame size per backpressured peer; the relay
does not continue reading the peer socket while that message is pending. Peer
close, relay stop and transport failure release the retained allocation.

This mechanism is independent of the outbound control queue reservation in
`TUNNEL_RELAY_CONTROL_RESERVATION.md`. It does not reorder messages and does
not implement protocol-level `WINDOW_UPDATE`; explicit per-channel credit
accounting remains a subsequent stage.

## Validation

- `flvm#153`: a result-bearing gateway callback returns backpressure once, the
  gateway remains authenticated, and retrying the exact same wire message
  delivers it once.
- `flvm#156`: real loopback WebSocket-to-TCP relay test sends multiple 4 KiB
  data frames through a one-frame bridge buffer, drains the destination, and
  verifies byte-exact ordered delivery and channel survival.
- `make -j2 all`
- `bin/run_tests 'flvm[141-162]' -v -e`
