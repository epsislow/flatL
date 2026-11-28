# FlatRuntime WebSocket nonblocking listener accept

## Goal

Integrate the runtime-owned `FlatIoService` with native WebSocket listeners and
move TCP accept ownership to the I/O service thread. Keep VM execution on the
scheduler and preserve the existing registry ownership model.

## Archive 396 implementation

- [x] Replace `FlatRuntime::io_reactor` with `FlatRuntime::io_service`; the
  service encapsulates the reactor.
- [x] Create the service with the runtime and start its owner thread lazily on
  the first listener.
- [x] Make listener descriptors nonblocking and expose a borrowed descriptor
  accessor through transport and registry layers.
- [x] Register listener READ readiness using monotonic listener IDs as tokens.
- [x] Accept at most 32 pending TCP connections per readiness callback.
- [x] Place accepted peer IDs into a runtime-owned queue bounded to 1024 entries.
- [x] Add `flat_runtime_ws_server_next_peer()` for nonblocking dequeue.
- [x] Preserve `flat_runtime_ws_server_accept()` as a queue-backed waiting API.
- [x] Remove listener readiness before closing its registry entry.
- [x] Stop/join the I/O service before destroying runtime state and registry.
- [x] Add `flvm[85]` for loopback acceptance, queue delivery, duplicate
  suppression, compatibility accept, and explicit close.

## Invariants

- The I/O callback never executes FlatL or VM code.
- The service owns its thread and reactor; the registry owns listeners and peers.
- Reactor tokens are listener IDs, not descriptors, and IDs are never reused.
- Listener sockets are nonblocking; accepted peers still use the synchronous
  handshake/frame transport in this increment.
- A readiness event racing with listener close cannot resurrect a listener:
  registry lookup rejects closed IDs.
- The pending peer queue is bounded; overflow connections are closed.
- Runtime teardown joins the service before freeing registry/runtime resources.

## Validation

- `make -j2 all`
- `make docs`
- `bin/run_tests 'flvm[76-85]' -v -e`

## Remaining work

- Incremental nonblocking HTTP Upgrade state machine.
- Nonblocking per-peer frame parser and writer.
- Bounded outgoing queues and backpressure.
- Event broker publication for connection/open/receive/close/error.
- FlatL `sockets.wsListen()` / `sockets.wsStop()` surface.


## Archive 397 follow-up — peer mutex lifetime

A peer record is retained in the registry list after `close_peer()`. Therefore
its send/receive mutexes must also remain initialized until
`registry_destroy()`, which owns the single final destruction for all records.
`close_peer()` now closes the native descriptor and marks it invalid but does
not destroy those mutexes. This fixes Android bionic FORTIFY aborts when
explicit peer close is followed by runtime destruction. The existing `flvm[85]`
test covers multiple explicitly closed peers plus a still-open peer at teardown.
