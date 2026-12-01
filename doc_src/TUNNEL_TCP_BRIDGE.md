# Remote Tunnel TCP bridge

`FlatTunnelTcpBridge` composes the authenticated TCP_OPEN manager and the bounded TCP forwarder into one host-facing adapter. It is native-only and is driven by the relay owner's event loop.

## Ownership and lifecycle

Create the bridge with a destination policy, `FlatTunnelTcpOpenConfig`, `FlatTunnelTcpForwardConfig`, optional `FlatTunnelTcpListenerConfig`, optional `FlatTunnelUdpBridgeConfig`, and callbacks. A zero `listener.max_listeners` disables listener support; a zero `udp.max_sockets` disables UDP support. The policy must outlive the bridge. `send_message` must synchronously copy/queue the supplied message before returning. It returns `0` when queued, `1` for retryable data backpressure, and a negative value for a fatal error. Control messages (`TCP_OPENED` and `TCP_CLOSE`) must be accepted (`0`); the host should size its control queue accordingly.

For authenticated peer messages, call `flat_tunnel_tcp_bridge_message(bridge, peer_id, message)` on the relay event-loop thread:

- `TCP_OPEN` starts policy validation, asynchronous DNS, numeric-address policy validation and pinned nonblocking connect. Completion queues `TCP_OPENED`; on success the bridge attaches and owns the destination descriptor.
- `TCP_DATA` is appended to the bounded peer-to-destination queue. `-2` means bounded backpressure; the host must retain/retry the input frame rather than drop it.
- `TCP_SHUTDOWN_WRITE` schedules destination write-half-close after queued bytes drain.
- `WINDOW_UPDATE` adds bounded destination-to-peer send credit for that channel. Session-scoped (`channel_id=0`) credit is used when aggregate flow control is enabled.
- `TCP_CLOSE` cancels a pending open or closes an established forwarder channel.
- `TCP_LISTEN` creates a bounded nonblocking listener when listener support is configured; `TCP_LISTENED` reports the bound port or failure.
- `TCP_ACCEPTED` is emitted for each accepted socket. Its `related_channel_id` is relay-assigned and the accepted socket is attached to the same forwarder as outbound channels.
- `TCP_STOP_LISTENER` closes the listening socket only; accepted channels remain alive.
- `UDP_BIND` opens a bounded native UDP socket and returns `UDP_BOUND` with the actual port.
- `UDP_DATAGRAM` sends one complete datagram to an authorized numeric destination; received datagrams are returned with their source address and port.
- `UDP_CLOSE` closes one UDP channel. UDP has bounded per-peer/global socket quotas and one retained inbound datagram per socket when the relay queue is full.
- Other message types return `1` (not handled by this bridge).

Call `flat_tunnel_tcp_bridge_poll()` regularly from the same relay loop. It drives resolver/connect completions and nonblocking stream I/O. Call `flat_tunnel_tcp_bridge_peer_closed()` when an authenticated peer disconnects. Destroy the bridge only after the relay loop has stopped dispatching callbacks.

## Data flow and backpressure

Destination reads are copied into a bounded queue and delivered as `TCP_DATA`. If `send_message` returns `1`, the forwarder retains the bytes and retries on a later poll. Peer data is copied into a bounded queue and written with nonblocking partial-write handling. The forwarder applies per-channel buffer limits, an aggregate queued-byte limit and a per-channel poll I/O budget. The host must not acknowledge/drop an incoming `TCP_DATA` frame when `bridge_message` returns `-2`.

The successful `TCP_OPENED` includes the numeric destination port returned by the connector. When `forward.window_bytes` is enabled, the bridge follows it with an initial channel-scoped `WINDOW_UPDATE` granting peer-to-destination receive credit. Failure responses use nonzero status, zero port and a short error string. The bridge emits `TCP_CLOSE` when both half-close directions complete and buffers drain, or when an established stream fails.

The forwarder requires peer-granted credit before sending destination-to-peer `TCP_DATA`. It replenishes the opposite direction only after bytes have been written to the destination socket. Configure `forward.window_bytes` no larger than `forward.per_channel_buffer_bytes`; leave it zero only for legacy deployments that intentionally do not negotiate protocol flow control. UDP datagrams do not consume TCP flow-control credit; they use bounded datagram sizes, socket quotas, per-poll work limits, and one pending datagram per socket.

## Integration boundary

This bridge is the composition layer, not an automatic mutation of `FlatTunnelWsRelay`. The host must route authenticated peer messages into `bridge_message`, call `bridge_poll` on each event-loop iteration, route peer-close notifications, and provide `send_message` backed by the relay's bounded outbound queue. The native relay routes TCP_LISTEN only after the host-supplied `authorize_tcp_listen` callback explicitly allows the bind address and port; it is deny-by-default. UDP_BIND likewise requires the host-supplied `authorize_udp_bind` callback. UDP destination datagrams are checked against the destination policy and currently accept numeric IP literals only; DNS-based UDP destination resolution remains separate work. See [Remote Tunnel UDP bridge](TUNNEL_UDP_BRIDGE.md).


## Session-aggregate TCP flow control (archive 508)

Set `FlatTunnelTcpForwardConfig.session_window_bytes` to enable a second byte
window shared by every TCP channel belonging to the same authenticated peer.
It requires the per-channel `window_bytes` setting; zero preserves the earlier
per-channel-only behavior. The relay advertises the session window once, after
the first channel's successful `TCP_OPENED`, using `WINDOW_UPDATE` with
`channel_id=0`. Per-channel updates continue to use their nonzero channel IDs.

For destination-to-peer traffic, both the channel and session credits must be
available. Reads are bounded by the remaining credit after accounting for
bytes already staged across all channels of that peer. Credit is consumed only
when the outbound callback accepts the bytes. For peer-to-destination traffic,
received bytes consume both receive windows; successful writes to destination
sockets replenish both. When a channel closes, its unsent receive bytes are
returned to the session window if the peer still has other active channels.


## TCP listener / accepted channels (archive 509)

Set `listener.max_listeners`, `listener.max_accepted_sockets`,
`listener.max_accepts_per_poll`, and `listener.default_backlog` to enable the
listener manager. Accepted sockets are forwarded by the same `FlatTunnelTcpForwarder`;
they therefore share its queue and flow-control limits. The relay assigns
accepted channel IDs from the high-bit range (`0x80000000..0xfffffffe`);
client-created channel IDs must remain below `0x80000000`. Stopping a listener
does not close already accepted channels. See
[Remote Tunnel TCP listener](TUNNEL_TCP_LISTENER.md) for the complete lifecycle.
