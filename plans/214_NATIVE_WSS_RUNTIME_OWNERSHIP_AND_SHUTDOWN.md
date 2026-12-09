# Native WSS Runtime Ownership and Shutdown

## Goal

Make native WebSocket clients runtime-owned through the complete FlatL run
lifecycle. A script that exits without explicitly calling `sockets.wsClose()`
must not leave a background reader, TLS session, socket descriptor, or runtime
socket-registry entry behind.

## Implementation

- Add a runtime helper that atomically detaches one client registry entry at a
time under `socket_mutex`, then stops the event client and joins its reader
outside that lock. Reader shutdown can publish the terminal `close` event back
into the runtime, so joining while holding the registry mutex is forbidden.
- Include WebSocket client cleanup in the runtime raw-transport shutdown
participant. Runtime-wide CANCEL therefore closes registered WSS/WS clients
alongside TCP and UDP resources.
- Run the same cleanup at the common `flat_runtime_run()` teardown boundary.
This covers normal root completion and graceful DRAIN paths, which do not
necessarily invoke the CANCEL coordinator.
- Keep explicit `sockets.wsClose(socketId)` behavior unchanged and idempotence
at the registry boundary unchanged: explicit close removes the entry first;
run teardown only sees clients still registered.

## Concurrency contract

- Registry lookup/send and close-all detach are serialized by `socket_mutex`.
- No client stop/join occurs while holding `socket_mutex`.
- Event-client stop sets the stop flag, joins the reader, and only then destroys
the transport, preserving the existing 100 ms receive deadline and the single
terminal-close publication guard.
- A send already holding the registry/client send locks is allowed to finish
under its existing bounded send timeout before shutdown detaches that client.

## Validation

`flvm#231` starts three independent public `wss.connect()` clients and exits
without explicitly closing any of them. A local TLS/WebSocket peer validates
that runtime teardown sends a masked WebSocket CLOSE (status 1000) on all three
connections. Successful completion also verifies that the FlatL run teardown
can destroy the runtime after removing all client registry entries.

The focused validation set is `flvm[222-231]`, `flvm[072]`,
`tls[019-022]`, plus the documentation build. Full suite, benchmarks, and
non-POSIX platform builds are outside this stage.
