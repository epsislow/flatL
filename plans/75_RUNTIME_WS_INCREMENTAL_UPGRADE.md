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


## Archive 400 — runtime/reactor integration

- [x] Store the `FlatWsServerUpgrade` state in each registry-owned peer record.
- [x] Expose registry operations to begin and advance an upgrade, retrieve the
  borrowed peer descriptor, and report the owning listener ID.
- [x] Register accepted peer descriptors with `FlatIoService` using READ
  readiness while parsing headers and WRITE readiness while sending the 101
  response.
- [x] Use a high-bit peer-token namespace distinct from listener IDs; registry
  IDs are constrained to the low 63-bit range.
- [x] Publish accepted peer IDs only after the full 101 response is written.
- [x] Preserve `flat_runtime_ws_server_upgrade()` as an idempotent compatibility
  check for peers already upgraded by the runtime service.
- [x] Serialize peer readiness updates against explicit close and clean up
  pending upgrade states after joining the I/O service during runtime teardown.
- [x] Add `flvm[87]` for split handshakes, independent progress across peers,
  valid 101 responses, and pending-handshake teardown.

### Validation

- `make -j2 all`
- `bin/run_tests 'flvm[85-87]' -v -e`
- `make docs`
- Full `make test` is required on the user's Termux environment before accepting
  this archive as the new base.

### Boundary

The native runtime now drives HTTP Upgrade asynchronously, but all WebSocket
frame receive/send operations are still synchronous. The next increment should
introduce per-peer frame parsing state and readiness registration without
executing VM code on the I/O thread. Handshake deadlines should be added with
that lifecycle work or before exposing a long-running public listener API.
