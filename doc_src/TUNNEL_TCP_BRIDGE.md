# Remote Tunnel TCP bridge

`FlatTunnelTcpBridge` composes the authenticated TCP_OPEN manager and the bounded TCP forwarder into one host-facing adapter. It is native-only and is driven by the relay owner's event loop.

## Ownership and lifecycle

Create the bridge with a destination policy, `FlatTunnelTcpOpenConfig`, `FlatTunnelTcpForwardConfig`, and callbacks. The policy must outlive the bridge. `send_message` must synchronously copy/queue the supplied message before returning. It returns `0` when queued, `1` for retryable data backpressure, and a negative value for a fatal error. Control messages (`TCP_OPENED` and `TCP_CLOSE`) must be accepted (`0`); the host should size its control queue accordingly.

For authenticated peer messages, call `flat_tunnel_tcp_bridge_message(bridge, peer_id, message)` on the relay event-loop thread:

- `TCP_OPEN` starts policy validation, asynchronous DNS, numeric-address policy validation and pinned nonblocking connect. Completion queues `TCP_OPENED`; on success the bridge attaches and owns the destination descriptor.
- `TCP_DATA` is appended to the bounded peer-to-destination queue. `-2` means bounded backpressure; the host must retain/retry the input frame rather than drop it.
- `TCP_SHUTDOWN_WRITE` schedules destination write-half-close after queued bytes drain.
- `WINDOW_UPDATE` adds bounded destination-to-peer send credit for that channel. Session-scoped (`channel_id=0`) credit is not used by this TCP bridge.
- `TCP_CLOSE` cancels a pending open or closes an established forwarder channel.
- Other message types return `1` (not handled by this bridge).

Call `flat_tunnel_tcp_bridge_poll()` regularly from the same relay loop. It drives resolver/connect completions and nonblocking stream I/O. Call `flat_tunnel_tcp_bridge_peer_closed()` when an authenticated peer disconnects. Destroy the bridge only after the relay loop has stopped dispatching callbacks.

## Data flow and backpressure

Destination reads are copied into a bounded queue and delivered as `TCP_DATA`. If `send_message` returns `1`, the forwarder retains the bytes and retries on a later poll. Peer data is copied into a bounded queue and written with nonblocking partial-write handling. The forwarder applies per-channel buffer limits, an aggregate queued-byte limit and a per-channel poll I/O budget. The host must not acknowledge/drop an incoming `TCP_DATA` frame when `bridge_message` returns `-2`.

The successful `TCP_OPENED` includes the numeric destination port returned by the connector. When `forward.window_bytes` is enabled, the bridge follows it with an initial channel-scoped `WINDOW_UPDATE` granting peer-to-destination receive credit. Failure responses use nonzero status, zero port and a short error string. The bridge emits `TCP_CLOSE` when both half-close directions complete and buffers drain, or when an established stream fails.

The forwarder requires peer-granted credit before sending destination-to-peer `TCP_DATA`. It replenishes the opposite direction only after bytes have been written to the destination socket. Configure `forward.window_bytes` no larger than `forward.per_channel_buffer_bytes`; leave it zero only for legacy deployments that intentionally do not negotiate protocol flow control.

## Integration boundary

This bridge is the composition layer, not an automatic mutation of `FlatTunnelWsRelay`. The host must route authenticated peer messages into `bridge_message`, call `bridge_poll` on each event-loop iteration, route peer-close notifications, and provide `send_message` backed by the relay's bounded outbound queue. TCP listeners/accept, UDP forwarding and a production relay executable/configuration remain separate work.
