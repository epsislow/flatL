# Native sockets API documentation audit — archive 410

## Goal

Make `doc_src/natives/sockets.md` the complete reference for every function
currently registered by the FlatL `sockets` native module. The documentation
must describe the implemented API, not planned server operations.

## Registered API inventory

The inventory is checked against `src/lib/mod_sockets.c` and
`src/lib/native_registry.c`:

- `sockets.wsSupported()`
- `sockets.wsConnect(url, connectTimeoutMs?, maxFrameBytes?)`
- `sockets.wsSend(socketId, message)`
- `sockets.wsSendBinary(socketId, bytes)`
- `sockets.wsClose(socketId)`
- `sockets.wsListen(host, port, backlog?)`
- `sockets.wsStop(listenerId)`
- `sockets.wsSource(listenerId)`
- `sockets.wsServerSend(peerId, message)`
- `sockets.wsServerSendBinary(peerId, bytes)`
- `sockets.wsServerClose(peerId)`
- `sockets.wsPeerState(peerId)`
- `sockets.wsListenerState(listenerId)`
- `sockets.wsListenerPeers(listenerId)`
- `sockets.wsServerCloseAll(listenerId)`

## Documentation requirements

- Separate WebSocket client operations from native server listener operations.
- Give every registered function a signature, parameter constraints, return
  value, behavior, failure behavior and an example.
- Explain that client socket IDs, server listener IDs, server peer IDs and
  event source IDs are distinct numeric handles.
- Document `connection` listener events and peer `open`, `receive`, `close`,
  and `error` events, including payload shapes and `task.spawnFor()` usage.
- Explain native/browser client differences and native-only server support.
- State that `wsSupported()` reports client transport support; it does not
  report whether the native server listener is compiled in.
- Explicitly state that server peer send/close are not yet FlatL native
  functions. Client `wsSend*`/`wsClose` must not be used with server peer IDs.

## Implementation boundary

Documentation-only. No runtime, native function, ABI or transport behavior is
changed. The next implementation milestone is FlatL server peer send/close
operations backed by the existing bounded nonblocking outbound queue.


## Archive 411 follow-up

The server peer API is now implemented and registered: `wsServerSend`,
`wsServerSendBinary`, and `wsServerClose`. The canonical Native Sockets page
was extended with signatures, arguments, return values, error/backpressure
semantics, queue limits, UTF-8 behavior and a runnable native TEXT echo example.


## Archive 413 follow-up

The API inventory now includes `wsPeerState()` and `wsListenerState()`. The
canonical reference documents all lifecycle values, closed-versus-unknown ID
semantics, snapshot behavior, and argument errors. `flvm#97` verifies the
FlatL-visible state values and the loopback server lifecycle. The sockets
module now registers fifteen functions.


## Archive 416 follow-up

The API inventory now includes `wsServerCloseAll(listenerId)`. The reference
explains its listener-stop boundary, graceful CLOSE queueing, retry behavior
after partial backpressure, and transport-level cleanup for peers that have not
completed HTTP Upgrade. `flvm#99` verifies three simultaneous client CLOSE
frames and all three peer close events. The sockets module now registers fifteen
functions.
