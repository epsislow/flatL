# Remote Tunnel bounded TCP stream forwarder

`FlatTunnelTcpForwarder` (`flat_tunnel_tcp_forward.h/.c`) is a native-only, nonblocking data-plane primitive for an already-open `(peer_id, channel_id)` TCP channel. It is intentionally separate from the WebSocket relay and TCP_OPEN orchestration: the relay host supplies the peer-message callbacks and drives `poll()` from its event loop.

## Data directions

- Peer `TCP_DATA` is copied into a bounded `to_socket` queue and written with nonblocking, partial-write support.
- Destination socket reads are copied into a bounded `to_peer` queue and delivered through `send_data`. Callback result `0` means the bytes were copied/queued, `1` means backpressure and the forwarder retains them, and `-1` is fatal.
- `send_shutdown_write` uses the same `0` accepted / `1` backpressure / `-1` fatal convention. It is retried while the destination EOF has been observed and queued data has drained.
- Peer `TCP_SHUTDOWN_WRITE` is propagated to the destination only after all peer-to-destination bytes have been written.
- The channel closes cleanly only after both write halves are shut down, destination EOF is observed, peer shutdown notification is accepted and both queues are empty. Explicit `TCP_CLOSE` and peer disconnect discard queues and close the destination socket.

## Resource limits

Configuration bounds channel count, each directional per-channel queue, aggregate queued bytes and per-channel bytes processed per poll. Reads stop when either per-channel or global queue capacity is exhausted. No unbounded buffering or blocking socket operation is used. A peer callback must copy the supplied bytes synchronously if it returns success.

## Integration boundary

The forwarder owns attached socket descriptors. The relay host must route incoming `TCP_DATA`, `TCP_SHUTDOWN_WRITE` and `TCP_CLOSE` messages to the matching methods, enqueue outgoing `TCP_DATA` and `TCP_SHUTDOWN_WRITE` from callbacks, and call `flat_tunnel_tcp_forward_poll()` regularly. This milestone does not automatically wire the forwarder into `FlatTunnelWsRelay`, does not implement `WINDOW_UPDATE`, and does not change the FLEditor in-memory virtual network.

## Validation

`flvm#161` uses a real loopback TCP connection to validate both data directions, callback backpressure retry, peer half-close, remote EOF propagation, clean close and queue accounting.
