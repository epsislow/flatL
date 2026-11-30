# FlatL Remote Tunnel — WebSocket gateway adapter

Archive 489 adds the server-side protocol adapter paired with
`FlatTunnelWsAdapter`. It implements the FLT1 connection handshake and
authenticated message boundary. It is not a listening server, relay process,
or TCP/UDP forwarder.

## Responsibilities

`FlatTunnelWsGateway` accepts one complete WebSocket message at a time and
uses callbacks to send complete binary messages, verify credentials, close the
underlying transport, and receive authenticated operations. It:

- accepts only binary WebSocket messages containing exactly one valid FLT1 frame;
- accepts HELLO only in the initial state and replies with HELLO_ACK containing
  the negotiated v1 version;
- accepts AUTH only after HELLO and calls the host-supplied verifier;
- returns AUTH_OK on success or AUTH_ERROR with a nonzero status and diagnostic
  on rejection;
- dispatches TCP/UDP operation messages only after authentication;
- automatically responds to FLT1 PING with PONG;
- rejects repeated or out-of-order handshake/control messages;
- closes the session on malformed protocol input, failed authentication or
  transport send failure.

The gateway does not retain credentials: the verifier receives a borrowed
pointer into the current input frame and must not retain it. Authentication
policy, token storage/rotation, rate limiting by remote address, destination
allowlists, DNS/IP filtering and operation authorization remain host duties.

## API and ownership

Header: `include/flat_tunnel_ws_gateway.h`.

- `flat_tunnel_ws_gateway_create(callbacks, context, max_frame_bytes)` creates
  a serialized per-connection session. The host owns the WebSocket connection.
- `flat_tunnel_ws_gateway_receive(gateway, opcode, bytes, length)` feeds one
  complete WebSocket message; opcode must be binary (`2`).
- `flat_tunnel_ws_gateway_send(gateway, message)` sends an operation only after
  successful authentication. Handshake and heartbeat types are adapter-owned.
- `flat_tunnel_ws_gateway_transport_closed()` marks the session terminal and
  closes its logical channels in the session state.
- `destroy()` releases session memory.

All calls must be serialized on one connection event loop. Callbacks must not
re-enter or destroy the gateway object. The send callback must synchronously
consume the supplied bytes and send exactly one complete binary WebSocket
message; it must not retain the pointer.

## Paired handshake and interoperability

The expected exchange is:

1. Client `HELLO` → gateway `HELLO_ACK`.
2. Client `AUTH` → gateway verifier → `AUTH_OK` or `AUTH_ERROR`.
3. Authenticated TCP/UDP operations are dispatched in both directions.
4. FLT1 PING is answered with PONG independently of WebSocket control PING.

`flvm#153` connects the client and gateway adapters with bounded in-memory
message queues (without callback reentrancy). It verifies successful and
rejected authentication, both directions of operation dispatch, heartbeat
nonce matching and terminal close state.

## Current integration boundary

The adapters are now paired and have an executable interoperability test, but
neither is yet bound to `flat_ws_transport`, `flat_ws_event_client_browser`,
or the accepted-peer WebSocket server registry. The next integration step is
to attach these callbacks to actual native and browser WebSocket lifecycles,
then exercise a real loopback client-to-gateway exchange. No relay executable,
CLI/configuration, TCP/UDP forwarding, flow-credit accounting or FLEditor
Connect/Disconnect controls are included in this archive.


## Native transport binding

Archive 490 adds `FlatTunnelWsNativePeer`, which takes ownership of an already-upgraded native WebSocket peer and drives this gateway adapter using the native server transport. Listener accept, HTTP Upgrade, peer admission and relay-wide lifecycle remain host responsibilities. See [Native Tunnel WebSocket Binding](TUNNEL_WEBSOCKET_NATIVE.md).
