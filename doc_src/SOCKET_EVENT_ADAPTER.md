# Socket event adapter contract

This document describes the C-side event adapter boundary used by socket transports. It does **not** claim that a FlatL `sockets` transport module or a WebSocket/TCP/UDP implementation is available yet.

All socket transports share the event source namespace `socket`. A connection is represented in FlatL by an ordinary positive NUMBER `socketId`; it is not an object and has no methods or properties. The transport adapter owns the mapping between that number and its native connection state.

The host adapter publishes lifecycle/data events through `flat_runtime_socket_event_publish()` (`include/flat_runtime_socket_event.h`). The helper fixes `sourceKind` to `socket` and accepts only these event names:

| Event | Meaning |
|---|---|
| `open` | Connection has completed its transport handshake/open sequence |
| `receive` | Transport data has arrived: a WebSocket message, an arbitrary TCP stream chunk, or exactly one UDP datagram |
| `close` | Connection has closed |
| `error` | A transport error has occurred |
| `connection` | A server listener has completed an incoming connection handshake |

The payload is a single FlatL value. The event handler receives it as its first parameter; arguments bound in `task.spawnFor()` follow it. Payloads are deep-copied by the runtime event broker, so the producer may release its temporary pools after publication returns.

Example subscription (the transport must provide `socketId` and publish the events):

```flat
subscriptionId = task.spawnFor(socketId, 'socket', 'receive', #onReceive)

#onReceive(event)
  -- process the received payload
  OK
```

A transport adapter must treat a `-2` publication result as backpressure and retain/retry the event; `-3` is an explicit overflow error. It must not execute FlatL handlers from its callback or transport thread. Scheduler dispatch remains runtime-owned.

For raw TCP, a `receive` payload represents an arbitrary non-empty byte chunk,
not an application message. A remote FIN is reported after preceding data as a
receive payload with `eof: true`; this read-side EOF does not itself imply that
the local write side is closed. For UDP, each `receive` payload represents
exactly one datagram and includes its sender address/port. WebSocket continues
to publish complete reassembled messages. These transport-specific payload
contracts are being documented ahead of the raw TCP/UDP implementation; they
do not imply that raw sockets are already available.

## Current implementation boundary

The common event adapter is implemented for `open`, `receive`, `close`, `error`,
and server-listener `connection` events. Native server listeners expose a
separate listener source through `sockets.wsSource(listenerId)`. Its
`connection` payload is `{listenerId, peerId, sourceId}`; the peer `sourceId`
then identifies the peer's own `open`, `receive`, `close`, and `error` stream.
The native client and browser WebSocket adapters also use the shared `socket`
source kind. See [native sockets](natives/sockets.md) and
[WebSocket server](WEBSOCKET_SERVER.md).
