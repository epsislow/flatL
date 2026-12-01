# Remote Tunnel TCP_OPEN orchestration manager

Archive 501 adds `FlatTunnelTcpOpenManager`, the native orchestration stage
between the authenticated relay `TCP_OPEN` callback and the already implemented
asynchronous resolver and pinned nonblocking connector.

## Flow

1. The relay host receives an authenticated `FLAT_TUNNEL_TCP_OPEN` message and
   calls `flat_tunnel_tcp_open_submit(manager, peer_id, message)` from its
   serialized owner/event-loop callback.
2. The manager rechecks the hostname/port policy and submits bounded asynchronous
   DNS resolution. Duplicate `(peer_id, channel_id)` pairs are rejected.
3. Resolver completion is consumed only by `flat_tunnel_tcp_open_poll()` on the
   caller's thread. Every numeric answer has already passed destination policy;
   the connector independently checks it again.
4. The connector tries the exact numeric candidates with nonblocking TCP. Its
   deadline is the remaining part of the original DNS+connect deadline.
5. The manager invokes `on_result` on the polling thread. On success, the native
   socket descriptor is transferred to the callback, which should queue
   `TCP_OPENED` through the relay and retain the socket for the later forwarding
   stage. On failure, the callback receives `FLAT_TCP_INVALID_DESCRIPTOR` and
   an error/status.
6. The manager retains the `(peer, channel)` registry entry after successful
   open so duplicate opens remain blocked and peer/channel teardown can be
   associated with the connected stream.

## Relay host integration

The relay host wires the manager into its existing callbacks:

- `on_peer_message`: for `TCP_OPEN`, call `flat_tunnel_tcp_open_submit`; route
  other operation types to the existing handler. A synchronous policy denial,
  duplicate or capacity result should be translated to a `TCP_OPENED` failure.
- `on_peer_close`: call `flat_tunnel_tcp_open_peer_closed` before releasing peer
  state.
- `TCP_CLOSE`: call `flat_tunnel_tcp_open_close_channel` for that peer/channel.
- `on_result`: queue `TCP_OPENED` success/failure via
  `flat_tunnel_ws_relay_send`. On success, retain the transferred descriptor in
  the host's channel table for the next forwarding stage.
- `on_channel_close`: close/release the descriptor retained by the host.

All manager calls and callbacks are serialized on the relay owner thread. The
resolver workers do DNS only; they never invoke host callbacks. The manager's
poll is nonblocking and suitable for invocation after each relay poll cycle.
The `wait_ms` argument is reserved; the current implementation deliberately
never blocks the relay event loop while polling an individual connector.

## Bounds and lifecycle

- Resolver workers: 1–4.
- Resolver pending limit: 1–1024.
- Channel registry: 1–4096.
- One end-to-end DNS + connect deadline: 1–300000 ms.
- Duplicate channel IDs are rejected while the channel is pending or open.
- `TCP_CLOSE`, peer disconnect and manager destruction cancel DNS requests,
  destroy pending connectors and notify the host to close established sockets.
- A DNS completion arriving after channel cancellation is ignored.
- A successfully transferred socket is host-owned; manager teardown calls
  `on_channel_close` so the host can release it.

## Status and return values

`flat_tunnel_tcp_open_submit()` returns `0` when accepted asynchronously, `1`
for a duplicate channel, `2` for capacity exhaustion and `-1` for invalid or
policy-denied input. The asynchronous callback status distinguishes success,
failure, timeout and cancellation.

## Validation

`flvm#160` uses an actual loopback TCP listener and the hostname `localhost`.
It checks asynchronous resolution and pinned connect, callback-thread delivery,
channel duplicate rejection, transferred socket identity, explicit channel
cleanup and peer-disconnect cancellation of an in-flight DNS request. It is a
native orchestration test; the manager is native-only and is not included in the
browser WASM source graph.

## Boundary

This stage orchestrates opening a destination TCP socket but does not yet
forward TCP_DATA frames, queue partial writes, propagate half-close, process
WINDOW_UPDATE credit or enforce stream byte quotas. Those are the next relay
transport stage. The FLEditor local in-memory simulator remains independent.
