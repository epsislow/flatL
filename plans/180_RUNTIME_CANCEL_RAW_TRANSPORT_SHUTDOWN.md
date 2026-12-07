# Stage 704 — Runtime CANCEL: Raw TCP/UDP Transport Shutdown

## Goal

A runtime-wide `FLAT_RUNTIME_SHUTDOWN_CANCEL` must not leave tasks blocked on
runtime-owned raw TCP or UDP endpoints. The transport registries are closed
before the ready queue is globally woken, so close events can be published while
the runtime event broker is still alive.

## Implementation

- Added `flat_runtime_tcp_close_all()`:
  - closes every registered TCP peer using the existing close path;
  - publishes the normal socket CLOSE event;
  - stops every active TCP listener;
  - does not destroy the registry or its reactor (normal runtime teardown owns that).
- Added `flat_runtime_udp_close_all()`:
  - closes every registered UDP socket using the existing close path;
  - clears queued datagrams and pending receive state;
  - publishes the normal socket CLOSE event.
- `flat_runtime_shutdown_request(..., FLAT_RUNTIME_SHUTDOWN_CANCEL)` invokes both
  close-all hooks after releasing `runtime->mutex` and before waking the ready
  queue. This avoids re-entering the runtime event broker while holding the
  runtime lock.

## Semantics

- DRAIN is unchanged.
- CANCEL closes raw TCP peers/listeners and UDP sockets.
- TCP listener state `2` means stopped; UDP socket state `0` means closed.
- The transport registry and reactor are destroyed later by normal runtime
  teardown, after tasks have processed terminal events.

## Deliberate scope boundary

This stage covers runtime-owned **raw TCP and UDP** transports. Virtual TCP/UDP
adapters, WebSocket connections, tunnel relay/client resources, DNS jobs and MQ
subscriptions still require their own cancellation hooks and are not claimed as
covered by this stage.

## Tests

`flvm #213` creates a runtime-owned TCP listener and UDP socket, requests runtime
CANCEL, verifies both endpoints are closed/stopped, and destroys the runtime.

Targeted regression selection:
`bin/run_tests flvm[107,108,109,111,113,120,121,122,127,140,146,147,148,213] -v -e`

No full test suite is run.
