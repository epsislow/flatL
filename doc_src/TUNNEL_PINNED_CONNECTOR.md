# Remote Tunnel pinned nonblocking TCP connector

Archive 496 adds `FlatTunnelConnector` as the native connect stage after the
bounded asynchronous resolver.

## Security contract

- `flat_tunnel_connector_create(policy)` borrows a
  `FlatTunnelDestinationPolicy`; the policy must outlive the connector.
- `flat_tunnel_connector_start()` accepts only a successful
  `FlatTunnelResolveResult` with 1–16 numeric IPv4/IPv6 candidates.
- Every candidate is rechecked with
  `flat_tunnel_destination_policy_check_address()` before any socket is opened.
  This prevents a fabricated or stale result from bypassing the address/port
  policy.
- The connector accepts no hostname and never calls DNS. It connects directly
  to each exact `FlatTcpAddress` in resolver order.
- Candidates are attempted sequentially. A failed nonblocking connect is
  closed before the next candidate is attempted; a pending connect is monitored
  by `FlatIoReactor` for write/error/hangup readiness.
- The original deadline covers the entire candidate sequence; failover never
  resets it.

## API lifecycle

1. Create a connector with the destination policy.
2. Start it with a successful resolver result and a 1–300000 ms deadline.
3. Call `flat_tunnel_connector_poll(wait_ms)` from the relay's owner/event-loop
   thread. `wait_ms=0` is nonblocking. Status is `CONNECTING`, `CONNECTED`,
   `FAILED` or `TIMEOUT`.
4. On `CONNECTED`, call `flat_tunnel_connector_take_socket()` to transfer the
   native descriptor to the caller. The connector no longer owns that socket.
5. Cancel or destroy the connector when finished. Destroy closes any socket
   still owned by the connector and releases its reactor/platform reference.

A connector is single-use. The caller must close a descriptor returned by
`take_socket()`. The policy object must remain alive until connector destruction.

## Validation

`flvm#159` uses a real loopback listener and two same-port numeric candidates:
`127.0.0.2` (refused) followed by `127.0.0.1` (accepted). It verifies failover,
write-readiness completion, remote endpoint identity, descriptor ownership
transfer, rejection of failed resolver status, and rechecking that rejects a
fabricated private address.

## Boundary

This connector is a reusable native primitive. Archive 496 does not yet wire
resolver completion and connector lifecycle into the relay's authenticated
`TCP_OPEN` path, and it does not forward stream data. Bidirectional forwarding,
half-close, channel cleanup and per-channel/aggregate quotas remain separate
work. The FLEditor paired TCP sample continues to use the independent in-memory
virtual network, not the native connector.
