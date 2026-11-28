# Runtime I/O Service Thread

## Goal

Introduce one reusable owner-thread dispatch layer above `FlatIoReactor`,
without executing VM code on the networking thread.

## Archive 394

- [x] Add `FlatIoService` with a single optional owner thread.
- [x] Dispatch reactor readiness callbacks outside service locks.
- [x] Support registration add/modify/remove and explicit wake.
- [x] Make stop idempotent and join an in-flight callback before destroy.
- [x] Reject registrations after stop begins.
- [x] Add `flvm[83]` coverage for readiness dispatch, callback token, removal,
      stop/join and repeated stop.
- [x] Replace FlatRuntime's direct reactor ownership with `FlatIoService`.
- [x] Register listener descriptors and implement nonblocking accept.
- [ ] Add incremental HTTP Upgrade and WebSocket frame state machines.

## Invariants

- The I/O callback never executes FlatL or VM code.
- Registered descriptors remain owned by their caller.
- A callback may perform bounded native I/O and enqueue scheduler work.
- Service destruction must be serialized against all external API calls.
- The service cannot be stopped/destroyed from its own callback.

## Validation

`flvm[83]` checks that one owner thread receives a readiness event, the callback
gets the registered token, removal works, and stop wakes and joins the thread.


## Archive 396 — FlatRuntime integration

- `FlatRuntime` now owns `FlatIoService`; its reactor is encapsulated by the
  service rather than held as a separate runtime field.
- The service thread starts lazily on the first listener and is stopped/joined
  before registry teardown.
- Listener sockets are nonblocking and registered for READ readiness with the
  listener's monotonic registry ID as the opaque token.
- The I/O callback accepts at most 32 peers per readiness callback and places
  accepted peer IDs in a runtime-owned bounded queue (1024 entries).
- Added `flat_runtime_ws_server_next_peer()` for nonblocking queue consumption.
  The compatibility `flat_runtime_ws_server_accept()` now waits on the same
  accepted-peer queue rather than calling the native accept operation itself.
- Listener removal precedes registry close. Stale readiness tokens are harmless
  because the registry rejects operations on closed IDs.
- `flvm[85]` validates loopback accept, queue delivery, duplicate suppression,
  compatibility accept, and explicit close.

The accepted peer's HTTP Upgrade and WebSocket frame operations are still
synchronous. Peer readiness registration, incremental parsing, outgoing
queues/backpressure, and event broker publication are not part of this archive.
