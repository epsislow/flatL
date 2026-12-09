# Native FLT1 WebSocket transport binding

Archive 490 adds `flat_tunnel_ws_native.h/.c`, the native transport binding
between the archive 488/489 FLT1 protocol adapters and the existing native
WebSocket transports.

## Native client

`flat_tunnel_ws_native_client_connect()` opens a `ws://` or `wss://` connection
through `flat_ws_transport`, creates `FlatTunnelWsAdapter`, and immediately
sends the FLT1 HELLO frame. The supplied token is handled by the adapter's
bounded temporary credential buffer and is cleared by its existing handshake
logic.

The host drives the connection synchronously:

1. Call `flat_tunnel_ws_native_client_connect()`.
2. Repeatedly call `flat_tunnel_ws_native_client_poll()` from the same thread.
   A successful poll processes at most one received WebSocket event; `1` means
'timeout`, `2` means peer close and `-1` means failure.
3. Wait for the `on_ready` callback before sending operation messages.
4. Use `flat_tunnel_ws_native_client_send()` for authenticated FLT1 operations
   and `flat_tunnel_ws_native_client_ping()` for a nonce-tracked FLT1 heartbeat.
5. Call `flat_tunnel_ws_native_client_close()` or destroy the object.

WebSocket PING/PONG control frames are handled at the WebSocket layer and are
not passed to the FLT1 adapter. FLT1 PING/PONG remain separate protocol
messages. The native client is intentionally single-threaded: do not call its
methods concurrently or re-enter them from callbacks. Callback context supplied
to the constructor is preserved and passed unchanged to application callbacks.

For `ws://` URLs, the client requires a libcurl build advertising the `ws`
protocol. For `wss://` URLs, the shared transport entry point uses the native
OpenSSL WSS backend when TLS is enabled; it verifies the peer certificate and
URL hostname and does not require libcurl WebSocket protocol support.

## Native gateway peer

The host owns listener setup and the HTTP Upgrade policy. After
`flat_ws_server_listener_accept()` and a successful
`flat_ws_server_peer_accept_upgrade()` (or the equivalent incremental upgrade
flow), transfer the upgraded peer descriptor to
`flat_tunnel_ws_native_peer_create()`. Ownership transfers only if creation
succeeds; on failure the caller still owns and must close the descriptor. The
wrapper then owns that descriptor.

Drive each peer by calling `flat_tunnel_ws_native_peer_poll()`. It uses the
existing native WebSocket peer receive/send functions and the
`FlatTunnelWsGateway` state machine. Supply `verify_auth` and optional operation
and error callbacks; the callback context is passed through unchanged. Destroy
the wrapper to destroy its gateway and close the owned peer descriptor.

The gateway wrapper is per-peer. Archive 492 adds `FlatTunnelWsRelay`, which
owns a listener, a bounded peer table and incremental HTTP Upgrade states.
Do not share one native peer wrapper between connections. See
[Native Tunnel Relay Peer Manager](TUNNEL_WEBSOCKET_RELAY.md).

## Build and tests

The native source is included in `HTTP_SRC` and is not part of the browser WASM
source list. `make test-tunnel-ws-native TEST_BIN=/tmp/tunnel_ws_native_test`
compiles the native binding and its loopback test. `flvm#154` always starts a local native WebSocket listener, upgrades one peer,
and uses a small masked-frame test client to perform the real FLT1 handshake,
authenticate, send TCP_OPEN and verify TCP_OPENED in the reverse direction.
When the linked libcurl advertises the `ws` protocol, the same test also
exercises `FlatTunnelWsNativeClient` against that listener. Otherwise it reports
that the native client portion was skipped; the gateway peer loopback is still
fully exercised.

## Current boundary after archive 492

The native client and upgraded native gateway-peer wrappers connect the
protocol adapters to native transport APIs. The browser client binding now
connects `flat_ws_event_client_browser` to `FlatTunnelWsAdapter` through the
runtime event broker and a serialized `poll()` call; see
[Browser Tunnel WebSocket Binding](TUNNEL_WEBSOCKET_BROWSER.md). The host-side
binding test is present, but a real Emscripten build and browser run remain
required. There is still no relay executable, TCP/UDP destination forwarding, flow-credit
accounting, reconnect/heartbeat scheduler, CLI/configuration or FLEditor
Connect/Disconnect UI. The peer manager uses synchronous native peer sends;
application-level bounded outbound queues and a readiness-driven shared reactor
remain follow-up work. The local virtual network
simulator remains independent and offline.
