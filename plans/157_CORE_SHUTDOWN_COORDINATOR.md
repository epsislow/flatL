# Archive 705 — Core Shutdown Coordinator

## Goal

Introduce a native-agnostic Core primitive for coordinating shutdown participants.
This is the foundation for migrating native modules without direct module-to-module
shutdown calls and without circular header/link dependencies.

## Contract

`FlatShutdownCoordinator` owns a registry of named participants. A participant
provides two callbacks:

- `request_stop(context)`: non-blocking request to stop accepting work and begin
  local cancellation/cleanup.
- `poll(context)`: non-blocking progress check; returns COMPLETE (0), PENDING (1),
  or ERROR (negative).

Callbacks receive only their own context. They are called without a runtime mutex
held. The coordinator does not know native module types, runtime internals, sockets,
queues, or task structures.

## Ordering

Each participant declares an unsigned phase. `begin()` calls request callbacks in
ascending phase order. Participants in the same phase are independent; no participant
may synchronously wait for another participant. `poll()` advances all requested
participants without blocking.

## Safety

- Registration is allowed only before begin.
- Participant names are unique.
- Begin is idempotent and each request callback is invoked at most once.
- Poll errors are recorded and treated as terminal for that participant so shutdown
  can continue; the error count remains available to the shutdown report.
- Coordinator destruction owns registry memory only, never participant contexts.

## Scope of archive 705

This archive adds and compiles the generic Core coordinator and a standalone smoke
test. It does not yet migrate TCP/UDP/HTTP or wire all native participants into the
runtime lifecycle. Those migrations are subsequent stages; existing shutdown paths
remain unchanged in this archive.

## Verification

Run `test/core/shutdown_coordinator_smoke.sh`.
