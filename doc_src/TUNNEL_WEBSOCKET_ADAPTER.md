# FlatL Remote Tunnel — WebSocket/FLT1 client adapter

This document describes the transport-independent client adapter added for
archive 488. It connects a WebSocket implementation to the FLT1 frame and
operation-payload codecs. The paired server-side handshake adapter is described
in [Tunnel WebSocket gateway](TUNNEL_WEBSOCKET_GATEWAY.md). Neither adapter is
yet a complete FLEditor client or relay service.

## Responsibilities and boundary

`FlatTunnelWsAdapter` accepts complete WebSocket messages from a host transport
and sends complete binary WebSocket messages through a callback. It:

- requires binary WebSocket messages for FLT1 frames;
- validates the complete FLT1 frame and operation payload before dispatch;
- performs the client HELLO / HELLO_ACK / AUTH / AUTH_OK sequence;
- rejects application operations before authentication;
- automatically responds to FLT1 PING with PONG;
- permits one outstanding FLT1 PING and validates its matching PONG nonce;
- forwards authenticated TCP/UDP/control operation messages to the host callback;
- propagates terminal transport state and erases temporary credential memory.

The adapter does not open a WebSocket, own a socket, implement TCP/UDP
forwarding, apply `WINDOW_UPDATE` credit, resolve destinations, authorize
network access, retry/reconnect, schedule heartbeat timeouts, or publish
FlatRuntime events. Those are host/relay responsibilities in later stages.
The host transport owns WebSocket control frames (WebSocket PING/PONG/CLOSE);
FLT1 PING/PONG are separate application-level heartbeat messages.

## Client handshake

All messages are one complete binary WebSocket message containing exactly one
FLT1 frame. The handshake is ordered:

1. Client sends `HELLO` on control channel 0 with `min_version=1` and
   `max_version=1`.
2. Server replies `HELLO_ACK` on channel 0 with `selected_version:u16`.
   Version 1 is the only supported value. An unsupported or malformed reply
   terminates the adapter.
3. Client sends `AUTH` on channel 0 with the opaque token bytes.
4. Server replies with empty `AUTH_OK` on channel 0, or `AUTH_ERROR` containing
   a nonzero status and diagnostic text.
5. Only after `AUTH_OK` does the adapter invoke `on_ready` and permit
   `flat_tunnel_ws_adapter_send()` / `flat_tunnel_ws_adapter_ping()`.

`HELLO_ACK` uses previously unassigned frame type 7 and does not change the
FLT1 major version. The payload codec accepts exactly two bytes and requires
the selected version to equal version 1. The server-side session primitive
continues to negotiate from the client's HELLO range; the relay adapter must
encode the selected version in `HELLO_ACK` before accepting AUTH.

## Credential lifetime

The caller passes token bytes to `flat_tunnel_ws_adapter_start()`. The adapter
copies at most 256 bytes into a fixed-size in-memory buffer while waiting for
`HELLO_ACK`. Once the selected version is accepted, it encodes and sends AUTH,
then securely clears the temporary token buffer. The buffer is also cleared on
transport error, protocol/authentication failure, local close, transport close
and destruction. The adapter never writes credentials to logs or persistent
storage. The host must still avoid placing tokens in URLs, project files or
browser `localStorage`.

## API and ownership

Header: `include/flat_tunnel_ws_adapter.h`.

- `flat_tunnel_ws_adapter_create(callbacks, context, max_frame_bytes)` creates
  a serialized-event-loop adapter. Frame size must be at least 20 bytes and no
  larger than the FLT1 header plus maximum payload.
- `flat_tunnel_ws_adapter_start(adapter, token, length)` begins HELLO. The
  configured frame limit is checked against the complete AUTH frame before
  any handshake bytes are sent.
- `flat_tunnel_ws_adapter_receive(adapter, opcode, bytes, length)` receives
  one complete WebSocket message. `opcode` must be binary (`2`); text,
  continuation and WebSocket control frames are rejected at this boundary.
- `flat_tunnel_ws_adapter_send(adapter, message)` sends an operation message
  only after authentication. Handshake and heartbeat types are reserved for
  adapter-managed methods.
- `flat_tunnel_ws_adapter_ping(adapter, nonce)` sends one FLT1 PING. A second
  ping is rejected until the matching PONG arrives. Timeout scheduling is the
  host's responsibility.
- `flat_tunnel_ws_adapter_close()` requests host transport closure. The host
  must subsequently call `flat_tunnel_ws_adapter_transport_closed()` when its
  close callback arrives.
- `flat_tunnel_ws_adapter_transport_error()` and
  `flat_tunnel_ws_adapter_transport_closed()` deliver terminal transport
  outcomes. `destroy()` releases adapter memory.

The adapter is not internally synchronized. All methods and callbacks must be
serialized on one event loop. Callbacks must not re-enter adapter methods or
destroy the adapter; defer that work until the callback returns. `send_binary`
must send exactly one complete
binary WebSocket message and must not retain the supplied buffer. Decoded
message pointers are borrowed and valid only during `on_message`. Callbacks
must not destroy the adapter reentrantly; the host should schedule destruction
after the current callback returns.

## State machine

| State | Accepted inbound frame | Result |
|---|---|---|
| NEW | none | `start()` sends HELLO |
| HELLO_SENT | HELLO_ACK, or session ERROR | sends AUTH or fails |
| AUTH_SENT | AUTH_OK / AUTH_ERROR | authenticated or failed |
| AUTHENTICATED | operation frames, PING/PONG | dispatch, auto-PONG, or heartbeat match |
| CLOSING | none | waits for transport close callback |
| CLOSED | none | terminal |
| FAILED | none | terminal protocol/transport/auth failure |

A WebSocket disconnect invalidates the tunnel session. Reconnect must create a
new adapter/session and new logical channels; old TCP stream state is never
resumed implicitly.

## Validation

`flvm#152` exercises ordered HELLO/HELLO_ACK/AUTH/AUTH_OK, binary-only input,
AUTH rejection diagnostics, token-copy behavior, frame-size preflight,
operation forwarding, automatic PONG, matched heartbeat response, send failure,
close idempotence and terminal state transitions.

## Not yet implemented

- binding this adapter to the browser WebSocket event client or native
  `flat_ws_transport`;
- binding the paired gateway adapter to accepted native WebSocket peers;
- a relay listener/peer manager around the native gateway binding;
- a real browser Emscripten/WebSocket integration run (the host-side event-bridge test is present);
- TCP/UDP channel forwarding and `WINDOW_UPDATE` credit accounting;
- destination authorization, listener/bind policy and DNS/IP filtering;
- heartbeat timers, reconnect/backoff and FLEditor Connect/Disconnect UI;
- relay executable, config file, CLI, health/status endpoint and operations
  commands.

See [Remote Tunnel Operations](REMOTE_TUNNEL_OPERATIONS.md) for the intended
operator workflow. Commands must not be documented as executable until the
relay and CLI exist and their integration tests pass.


## Native transport binding

Archive 490 adds `FlatTunnelWsNativeClient`, which opens a native WebSocket connection and drives this adapter through a serialized polling API. Archive 491 adds `FlatTunnelWsBrowserClient`, which consumes the FLEditor browser WebSocket event broker through a serialized `poll()` API. See [Native Tunnel WebSocket Binding](TUNNEL_WEBSOCKET_NATIVE.md) and [Browser Tunnel WebSocket Binding](TUNNEL_WEBSOCKET_BROWSER.md).
