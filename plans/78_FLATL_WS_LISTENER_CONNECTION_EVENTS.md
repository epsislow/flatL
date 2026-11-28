# FlatL WebSocket listener connection events

## Goal

Expose accepted native WebSocket peers to FlatL without polling or blocking the
I/O service. Keep listener handles, peer transport handles, and event source IDs
as distinct positive numeric values.

## Contract

- `sockets.wsListen(host, port, backlog?) -> listenerId` remains unchanged.
- `sockets.wsSource(listenerId) -> sourceId` resolves the listener's stable
  event source.
- `task.spawnFor(sourceId, 'socket', 'connection', #handler)` receives an
  OBJECT `{listenerId, peerId, sourceId}` after HTTP Upgrade has fully flushed.
- The payload's `sourceId` is the accepted peer's event source; use it for the
  peer's `open`, `receive`, `close`, and `error` subscriptions.
- Use `peerId` only for transport operations.
- Listener and peer source IDs share the runtime-wide allocator with WebSocket
  client sources.
- The I/O callback queues native records only; FlatValue construction and
  event publication happen on the scheduler thread.
- Events that arrive before a listener subscription are retained by the bounded
  socket pre-subscription replay queue (256 per source / 4096 total).
- `wsStop()` stops accepting new connections but leaves the source mapping valid
  so queued connection events can be drained.

## Validation

`flvm#94` compiles a FlatL program that starts a listener, resolves its source,
registers a `task.spawnFor()` connection handler, then performs a real loopback
HTTP Upgrade from the C harness. The handler validates the numeric listener,
peer, and peer-source IDs. The test links the shared `FLVM_TEST_COMMON_OBJ`.

## Next

Expose peer send and close operations in FlatL, backed by the existing bounded
nonblocking outgoing queue and close-after-flush behavior. Add a multi-client
echo example and end-to-end coverage.
