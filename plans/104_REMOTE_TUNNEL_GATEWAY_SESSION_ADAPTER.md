# 104 — Remote Tunnel gateway WebSocket session adapter

## Goal

Provide the server-side FLT1 handshake/session boundary that pairs with the
client `FlatTunnelWsAdapter`, without coupling protocol state to a particular
WebSocket implementation.

## Delivered in archive 489

- `FlatTunnelWsGateway` owns one `FlatTunnelSession` per WebSocket peer.
- HELLO validation and HELLO_ACK version response.
- AUTH verification through a host callback; no credential retention.
- AUTH_OK / AUTH_ERROR response and terminal failure handling.
- Authenticated operation dispatch and automatic FLT1 PING/PONG.
- `flvm#153` paired client/gateway interoperability regression.
- API and integration-boundary documentation.

## Acceptance criteria

- [x] Reject text, malformed, oversized and out-of-order FLT1 messages.
- [x] Negotiate version 1 and return HELLO_ACK before AUTH is accepted.
- [x] Dispatch application operations only after successful authentication.
- [x] Reject credentials and close the gateway session on authentication failure.
- [x] Exercise both directions of operation messages and FLT1 heartbeat.
- [x] Keep adapter callbacks serialized and non-reentrant.
- [ ] Bind client adapter to native WebSocket transport.
- [ ] Bind client adapter to browser WebSocket events.
- [ ] Bind gateway adapter to accepted native WebSocket peers.
- [ ] Run a real loopback WebSocket interoperability test.
- [ ] Implement TCP/UDP forwarding and flow-credit accounting.

## Explicit non-goals

This milestone does not create a relay executable, CLI, configuration schema,
network listener, destination policy, TCP/UDP forwarding, FLEditor controls,
or reconnect/heartbeat timers. The local virtual network simulator remains
independent and unchanged.
