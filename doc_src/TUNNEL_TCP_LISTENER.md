# Remote Tunnel TCP listener and accepted channels

## Scope

The native relay can create an explicitly authorized TCP listener for an
 authenticated FLT1 peer, accept inbound TCP connections without blocking the
relay loop, and attach accepted sockets to the existing bounded TCP forwarder.
This is the server-side counterpart to `TCP_OPEN`.

## FLT1 lifecycle

1. The authenticated client sends `TCP_LISTEN` on a client-created channel ID.
2. The relay applies `authorize_tcp_listen`. The operation is denied when this
   callback is absent or rejects the requested bind address/port.
3. The bridge creates a nonblocking native listener and replies with
   `TCP_LISTENED`, including the actual bound port (important for port zero).
4. Each accepted socket receives a relay-assigned channel ID. The relay sends
   `TCP_ACCEPTED` on the listener channel with the accepted channel ID and the
   remote numeric address/port.
5. The accepted socket is attached to the ordinary TCP forwarder. The existing
   per-channel and per-session `WINDOW_UPDATE` credit, bounded queues,
   backpressure, partial writes and half-close behavior therefore apply.
6. `TCP_STOP_LISTENER` closes only the listening socket. Already accepted
   channels remain active. Peer disconnect closes its listeners and forwarded
   accepted channels.

## Channel ID allocation

Client-created channel IDs must be in `1..0x7fffffff`. The high-bit range
`0x80000000..0xfffffffe` is reserved for relay-assigned accepted TCP channels.
IDs are monotonic per peer and are not reused during that peer session. A
client must not initiate `TCP_OPEN`, `TCP_LISTEN`, or `UDP_BIND` using a
relay-reserved ID. It may use the accepted ID for `TCP_DATA`,
`TCP_SHUTDOWN_WRITE`, `TCP_CLOSE`, and channel-scoped `WINDOW_UPDATE`.

## Resource limits

`FlatTunnelTcpListenerConfig` bounds active peer ID ledgers, total listeners, total accepted channels,
accept work per listener per poll, and the OS listen backlog. When the accepted
socket quota is exhausted, the relay stops accepting more connections until a
forwarded accepted channel closes. Stopping a listener does not close accepted
sockets.

The manager binds numeric IPv4/IPv6 addresses only. An empty host selects the
IPv4 wildcard. Hostnames are not resolved for bind operations. The relay host
must explicitly authorize bind addresses and ports; the API does not expose an
arbitrary unauthenticated port-opening path.

## Integration boundary

The TCP listener manager and bridge integration are native relay primitives.
They do not yet constitute a standalone relay executable, deployment config,
UDP forwarding service, or FLEditor Remote Tunnel Connect/Disconnect UI. The
local FLEditor virtual network remains independent and offline.
