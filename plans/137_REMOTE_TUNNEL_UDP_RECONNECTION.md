# 137 — Remote Tunnel UDP reconnection and channel rebinding

## Goal

Recover the FLEditor UDP client after a Remote Tunnel transport is lost and a
new FLT1 session authenticates, without reviving stale channel identifiers or
replaying datagrams from the previous session.

## Semantics

- A transport failure invalidates all UDP FLT1 channels and drops queued
  outbound/inbound datagrams. UDP is best-effort; the client must not replay
  application datagrams across sessions.
- The virtual UDP sockets owned by the FlatRuntime remain alive. Their next
  send after authentication lazily allocates a fresh FLT1 channel and sends a
  new UDP_BIND.
- Sends fail closed while the transport is marked failed.
- Frames carrying old channel IDs are ignored after failure/restart.
- A successful restart is permitted only after the previous session's channel
  and pending queues have been fully cleared.

## Implementation

- Add `flat_tunnel_runtime_udp_client_restart()` to clear the failed state only
  when the client is empty.
- Invoke it from the FLEditor tunnel `on_ready` callback, alongside the TCP
  session restart, after a new authenticated FLT1 session is ready.
- Keep channel IDs monotonic for the lifetime of the client; stale IDs are
  never reused.

## Tests

- `flvm#175`: transport failure clears active channels and pending bytes,
  rejects sends while offline, restarts, binds surviving virtual sockets with
  new channel IDs, ignores stale-session datagrams, and continues delivery.
- The native lifecycle test is deterministic. A full browser/WebSocket
  reconnect E2E is a separate follow-up; this stage does not claim that relay
  reconnect timing has been exercised end-to-end.

## Validation

- `make test-tunnel-runtime-udp-reconnect TEST_BIN=/tmp/udp_reconnect_test`
- `bin/run_tests flvm[175] -v -e`
