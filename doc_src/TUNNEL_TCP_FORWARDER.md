# Remote Tunnel bounded TCP stream forwarder

`FlatTunnelTcpForwarder` (`flat_tunnel_tcp_forward.h/.c`) is a native-only, nonblocking data-plane primitive for an already-open `(peer_id, channel_id)` TCP channel. It is intentionally separate from the WebSocket relay and TCP_OPEN orchestration: the relay host supplies the peer-message callbacks and drives `poll()` from its event loop.

## Data directions

- Peer `TCP_DATA` is copied into a bounded `to_socket` queue and written with nonblocking, partial-write support.
- Destination socket reads are copied into a bounded `to_peer` queue and delivered through `send_data`. Callback result `0` means the bytes were copied/queued, `1` means backpressure and the forwarder retains them, and `-1` is fatal.
- `send_shutdown_write` uses the same `0` accepted / `1` backpressure / `-1` fatal convention. It is retried while the destination EOF has been observed and queued data has drained.
- Peer `TCP_SHUTDOWN_WRITE` is propagated to the destination only after all peer-to-destination bytes have been written.
- The channel closes cleanly only after both write halves are shut down, destination EOF is observed, peer shutdown notification is accepted and both queues are empty. Explicit `TCP_CLOSE` and peer disconnect discard queues and close the destination socket.

## Resource limits and flow control

Configuration bounds channel count, each directional per-channel queue, aggregate queued bytes and per-channel bytes processed per poll. Reads stop when either per-channel or global queue capacity is exhausted. No unbounded buffering or blocking socket operation is used. A peer callback must copy the supplied bytes synchronously if it returns success.

Set `window_bytes` to a nonzero value (no larger than the per-channel queue) to enable per-channel FLT1 byte-credit enforcement. The forwarder starts with no destination-to-peer send credit; the peer grants it with `WINDOW_UPDATE`. It never reads more destination bytes than the remaining credit after accounting for bytes already queued to the peer. Credit is consumed only when `send_data` accepts the bytes, so callback backpressure does not burn credit.

The opposite direction starts with `window_bytes` of local receive credit. Incoming `TCP_DATA` beyond that credit is rejected as a protocol/state error, while local queue saturation within valid credit remains retryable backpressure. Once bytes have actually been written to the destination socket, the forwarder emits a channel-scoped `WINDOW_UPDATE` for exactly those bytes. Credit is bounded by the configured window; zero, unknown-channel and overflowing grants are rejected. The callback used for `WINDOW_UPDATE` must synchronously queue control messages. A zero `window_bytes` retains legacy unlimited-credit behavior for callers migrating incrementally.

Set `session_window_bytes` to a nonzero value to add a second, peer-session-wide
credit ledger shared by all channels belonging to that peer. It requires
`window_bytes` to be enabled and is bounded to 256 MiB. The bridge advertises
this window once per peer with `WINDOW_UPDATE` and `channel_id=0`; repeated
channel opens do not re-advertise or reset it. Destination-to-peer reads require
both channel and session credit, with bytes staged in all sibling channel queues
counted against the shared budget. Peer-to-destination `TCP_DATA` consumes both
receive windows, and successful destination writes replenish both. Closing one
channel returns any still-queued inbound bytes to the session window when the
peer has other channels; closing the final channel releases the session ledger.

## Integration boundary

The forwarder owns attached socket descriptors. The relay host routes incoming `TCP_DATA`, `TCP_SHUTDOWN_WRITE`, `WINDOW_UPDATE` (channel 0 for the peer session, nonzero for a channel) and `TCP_CLOSE` messages to the matching methods, enqueues outgoing `TCP_DATA`, `TCP_SHUTDOWN_WRITE` and `WINDOW_UPDATE` from callbacks, and calls `flat_tunnel_tcp_forward_poll()` regularly. This does not change the FLEditor in-memory virtual network.

## Validation

`flvm#161` uses a real loopback TCP connection to validate both data directions, callback backpressure retry, peer half-close, remote EOF propagation, clean close and queue accounting.
