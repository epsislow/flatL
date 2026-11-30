# FLT1 Browser WebSocket Client Binding

## Purpose

`FlatTunnelWsBrowserClient` binds the transport-independent
`FlatTunnelWsAdapter` to the browser WebSocket implementation already used by
FLEditor. It does not create a second WebSocket implementation and does not
change the local virtual-network simulator.

## Lifecycle

1. `flat_tunnel_ws_browser_client_connect()` starts the browser WebSocket and
   subscribes to the runtime socket `open`, `receive`, `close` and `error`
   events for the supplied numeric socket ID.
2. The caller periodically invokes `flat_tunnel_ws_browser_client_poll()` on
   the browser/main thread. The browser WebSocket implementation publishes
   events into the runtime event broker; it never enters the VM directly.
3. On `open`, the binding starts the FLT1 handshake by sending binary `HELLO`.
   The copied token is erased immediately after the adapter accepts it.
4. Binary `receive` events are passed to `FlatTunnelWsAdapter`. Text messages
   are rejected by the adapter. WebSocket control frames remain the browser
   WebSocket implementation's responsibility.
5. After `AUTH_OK`, the adapter's ready callback fires and operation messages
   and FLT1 heartbeat become available.
6. `close` and `error` events terminate the adapter. Destroy the binding before
   destroying its `FlatRuntime`.

## API constraints

- All binding calls must be serialized on the browser/main thread.
- `poll(client, max_events)` consumes at most the requested number of queued
  runtime events; call it regularly while the connection is active.
- The binding owns its event subscriptions, event pools and browser transport
  client. The runtime itself remains caller-owned and must outlive the binding.
- The callback context and application callbacks are forwarded unchanged.
- The `send_binary` and `close_transport` slots supplied in the application
  callback structure are not used; the binding supplies those transport
  callbacks itself. `on_ready`, `on_message`, `on_error`, `on_closed` and
  `on_pong` are forwarded.
- The token is copied into a bounded 256-byte buffer and cleared after HELLO
  starts, or on error/destruction.
- A single event pump must own this object. Do not call it concurrently or
  destroy it from an adapter callback; defer destruction until the callback
  returns.

## Build and verification

The source is included only in `Makefile.wasm` when `http=1`. It is not part of
native `HTTP_SRC` and does not alter native socket or WebSocket transport code.

`make test-tunnel-ws-browser TEST_BIN=/tmp/tunnel_ws_browser_test` runs the
host-side event-bridge test with a deterministic fake browser transport. The
existing FLEditor WebSocket E2E remains the browser transport-level check. A
real Emscripten build and browser run are still required to validate this
binding in an actual browser.

## Not implemented here

This binding does not add FLEditor Connect/Disconnect controls, persistent
remote credentials, reconnect policy, relay discovery, TCP/UDP forwarding,
WINDOW_UPDATE credit accounting or a relay executable. The remote tunnel is
still optional; local virtual TCP/UDP continues to work independently.
