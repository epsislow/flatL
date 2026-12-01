# Plan 119 — Remote Tunnel TCP_LISTEN / ACCEPT channels

## Goal

Complete the server-side TCP listener path in the native Remote Tunnel relay,
reusing the existing FLT1 operation schema and bounded TCP forwarder.

## Delivered

- Added `FlatTunnelTcpListenerManager` with bounded peer-ledger, listener and accepted-socket
  quotas, nonblocking accept polling, per-listener accept work limits, peer
  teardown, listener stop, and relay-assigned accepted channel IDs.
- Added numeric IPv4/IPv6 remote-address formatting for `TCP_ACCEPTED` metadata.
- Integrated `TCP_LISTEN` and `TCP_STOP_LISTENER` into `FlatTunnelTcpBridge`.
- Accepted sockets attach to the same `FlatTunnelTcpForwarder` used by
  `TCP_OPEN`, inheriting per-channel/session flow control, queue limits,
  backpressure, partial writes and half-close.
- Added `authorize_tcp_listen` to the relay callbacks. TCP_LISTEN is deny-by-
  default; hosts must explicitly authorize the bind address and port.
- Added relay-assigned channel ID namespace: client-created IDs use the low
  half; high-bit IDs are reserved for accepted channels. The gateway rejects
  client-created TCP_OPEN/TCP_LISTEN/UDP_BIND operations in the reserved range.
- Added `flvm#163` for a real loopback listener, ephemeral port, accepted peer,
  relay-assigned channel IDs, accepted-quota pause/resume, stop-listener lifecycle
  and quota release. Extended `flvm#156` for authorization and TCP_ACCEPTED over
  a real authenticated WebSocket relay; extended `flvm#153` for reserved-ID
  rejection.

## Validation

- `make -j2 all`
- `bin/run_tests 'flvm[141-163]' -v -e` (23/23 PASS)

## Boundaries

This delivers native listener/accept primitives and bridge routing, not a
standalone relay service/CLI or user-facing FLEditor remote-tunnel controls.
UDP forwarding remains separate. Host deployment must provide a strict
`authorize_tcp_listen` policy before exposing the relay to untrusted peers.
