# 111 — Remote Tunnel pinned nonblocking TCP connector

## Goal

Connect only to numeric addresses already returned by the asynchronous resolver,
with a second defensive address-policy check and no post-authorization DNS.

## Implemented in archive 496

- `FlatTunnelConnector` borrows the destination policy and rechecks every
  candidate's family, address and port before opening a socket.
- Accepts only `FLAT_TUNNEL_RESOLVE_OK` results with 1–16 numeric candidates.
- Sequential IPv4/IPv6 candidate failover using nonblocking TCP connect.
- `FlatIoReactor` write/error/hangup readiness completes pending handshakes;
  `SO_ERROR` plus `getpeername()` confirms success.
- One monotonic end-to-end deadline spans all candidates.
- Explicit single-use lifecycle, cancellation, destruction and descriptor
  ownership transfer through `take_socket()`.
- `flvm#159` validates real loopback failover, endpoint pinning, ownership
  transfer and rejection of forged/private addresses.

## Not yet integrated

The resolver and connector remain standalone primitives. The native relay does
not yet create per-channel resolver/connector state from authenticated
`TCP_OPEN`, nor does it forward bytes after connection. Next stage: connect
these primitives to relay channel lifecycle, then implement bounded
bidirectional queues, partial writes, half-close and quotas. Keep the optional
Remote Tunnel separate from the offline FLEditor local simulator.
