# Runtime-owned WebSocket server resources

## Goal

Establish FlatRuntime as the lifecycle owner of the native WebSocket server registry and the generic I/O reactor. Expose a narrow C host API that routes listener/peer operations through the owning runtime rather than requiring callers to manage independent registries.

## Ownership model

- Each native FlatRuntime owns exactly one `FlatWsServerRegistry` and one `FlatIoService` when native WebSocket support is enabled. The service encapsulates its `FlatIoReactor`.
- The registry owns listener and accepted-peer descriptors inserted through its API.
- The service/reactor owns only its internal wake channel and registration table; it does not own registered descriptors.
- Runtime teardown stops/joins the I/O service before destroying the WebSocket registry, so no readiness callback can race registry teardown.
- The host must still prevent new runtime API calls from starting concurrently with `flat_runtime_destroy()`, as required by the existing runtime contract.
- Runtime listener/accept/upgrade/send/receive operations are currently synchronous wrappers. This archive establishes ownership and API boundaries; it does not yet register listener/peer descriptors with the reactor or create a background I/O thread.

## Public API

`include/flat_runtime_ws_server.h` exposes runtime-scoped operations:

- `flat_runtime_ws_server_listen()`
- `flat_runtime_ws_server_accept()`
- `flat_runtime_ws_server_upgrade()`
- `flat_runtime_ws_server_send()`
- `flat_runtime_ws_server_receive()`
- `flat_runtime_ws_server_close_peer()`
- `flat_runtime_ws_server_close_listener()`

New listener/accept and peer I/O operations are rejected once runtime shutdown has started. Close operations remain available during shutdown so hosts can release resources.

## Validation

`flvm[82]` verifies runtime-owned listener creation, explicit close, repeated ephemeral binds, and implicit cleanup of a listener intentionally left open when the runtime is destroyed.

## Deliberate non-goals

- No per-client thread.
- No reactor-driven accept/read/write loop yet.
- No event broker publication from native server peers yet.
- No FlatL `sockets.wsListen()` API yet.
- No claim of asynchronous or nonblocking behavior: registry operations remain synchronous in this milestone.

## Next step

Add reactor registration and a single runtime-owned I/O service thread. Begin with listener readiness and incremental nonblocking accept. Then add per-peer handshake/frame state machines, queued writes/backpressure, and event publication into the existing socket event broker. The I/O service must enqueue events only; it must never execute FlatL bytecode.

## Build boundary correction (archive 395)

The runtime's native server ownership is gated by `FLAT_WITH_WS_SERVER`, not
`FLAT_WITH_WEBSOCKET`. The latter continues to represent WebSocket client
support and remains enabled for browser WASM when `FLAT_WASM_BROWSER_WEBSOCKET`
is selected. The native server capability defaults on for native builds and
off whenever `FLAT_WASM_BUILD` is defined. WASM builds therefore retain the
JavaScript-backed WebSocket client without linking native reactor or registry
symbols. Server API calls return `-1` when that capability is unavailable.

The isolated `flvm[15]` lifecycle harness explicitly disables the native
server capability because it compiles `flat_runtime.c` without the native
server transport dependencies. This keeps that test focused on host snapshot
and runtime lifecycle semantics.


## Runtime listener readiness integration (archive 396)

The runtime creates `FlatIoService` with its registry, but starts the service
thread lazily on the first listener. Listener descriptors are registered for
READ readiness with the monotonic listener ID as token. The listener socket is
nonblocking. Each readiness callback accepts up to 32 peers and queues their
IDs for the host; it never runs FlatL or publishes VM values.

The pending accepted-peer queue is bounded at 1024 entries. `next_peer()` is
the nonblocking dequeue API; the legacy `accept()` API is retained as a
queue-backed waiting wrapper. Closing a listener removes its descriptor from
the service before closing the registry listener. Runtime destruction joins
the service before registry destruction.

This does not yet provide asynchronous peer reads or writes. HTTP Upgrade and
frame processing still use the existing synchronous transport functions.
