# Runtime WebSocket incremental HTTP Upgrade

## Goal

Replace the synchronous HTTP Upgrade operation with a reusable incremental
state machine that can be driven by the runtime I/O service. This is the first
step toward moving accepted peer protocol work off blocking host calls while
keeping all FlatL/VM execution on scheduler threads.

## Archive 399 — transport state machine

- [x] Add an opaque `FlatWsServerUpgrade` state object.
- [x] `flat_ws_server_upgrade_begin()` switches the accepted peer to
  nonblocking mode and allocates bounded handshake state.
- [x] `flat_ws_server_upgrade_step()` reads currently available request bytes,
  validates the HTTP/1.1 WebSocket Upgrade request, and advances a partial
  response write. Return values are `0` pending, `1` complete, `-1` error.
- [x] Keep the 16 KiB HTTP header bound and validate the same RFC 6455 fields
  as the synchronous API.
- [x] Read only through `CRLFCRLF`, leaving any pipelined first frame bytes in
  the socket for the frame parser.
- [x] `flat_ws_server_upgrade_destroy()` restores the peer's original blocking
  mode and releases state; peer descriptor ownership remains with the caller.
- [x] Add `flvm[86]` for empty readiness, partial request delivery, successful
  handshake, accept-key validation, blocking-mode restoration, and preservation
  of pipelined bytes.

## Invariants

- `step()` never waits for readiness; it only drains available input/output.
- A pending read or write returns promptly with `0`.
- The parser never consumes bytes after the HTTP header terminator.
- The state object does not own or close the peer descriptor.
- The existing synchronous `flat_ws_server_peer_accept_upgrade()` remains
  available and unchanged for compatibility.
- The caller must serialize `step()`/`destroy()` and destroy the state before
  closing the peer descriptor.

## Validation

- `make -j2 all`
- `bin/run_tests 'flvm[77-86]' -v -e`
- `make docs`

## Remaining work

- Store upgrade state in registry peer records and expose begin/step/status
  operations through the registry/runtime boundary.
- Register accepted peer descriptors with `FlatIoService`; READ readiness
  advances request parsing and WRITE readiness advances partial 101 writes.
- Define handshake timeout/deadline and failure cleanup policy.
- Implement the per-peer incremental WebSocket frame parser/writer.
- Add bounded outgoing queues/backpressure and publish peer lifecycle/data
  events through the runtime socket event source.
- Expose FlatL `sockets.wsListen()` / `sockets.wsStop()`.

## Boundary

Archive 399 provides the nonblocking transport state machine only. It is not yet
wired into `FlatRuntime` or the reactor; callers still drive `step()` manually.
The runtime's existing `flat_runtime_ws_server_upgrade()` remains synchronous
until the next integration increment.
