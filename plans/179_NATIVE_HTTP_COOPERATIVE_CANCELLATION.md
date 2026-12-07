# Stage 179 — Native HTTP Cooperative Cancellation

## Goal

Make runtime-wide CANCEL reach a task blocked in the synchronous native HTTP
client, without destroying its VM or transport resources from another thread.

## Design

- Add an optional `is_cancelled(user, task_id)` query to the task-native bridge.
- Query task cancellation under `scheduler_mutex`; a missing task is treated as
  cancelled. The callback never mutates task state or VM ownership.
- Extend the internal `FlatHttpRequest` transport descriptor with an optional
  cancellation callback and opaque user pointer.
- For libcurl, enable progress reporting only when the callback is supplied and
  abort at the next progress callback when cancellation is pending.
- Map `CURLE_ABORTED_BY_CALLBACK` to the transport diagnostic
  `HTTP request cancelled`. The scheduler's cancellation request remains the
  authoritative terminal outcome.
- Always release curl handles and header lists on the abort path before returning.

## Scope boundary

This checkpoint covers native libcurl HTTP only. It does not claim hard
interruption of arbitrary C handlers, nor cancellation of browser Fetch, raw
TCP/UDP, WebSocket, or resolver operations. Those transports need their own
interruptible ownership contracts.

## Tests

- `http[33]`: loopback transport success/status regressions plus an active
  response aborted by the cancellation progress callback.
- `flvm[181]`: runtime CANCEL while a worker task is inside synchronous
  `http.send`; verify the server observes peer close, the task reaches
  `FLAT_TASK_CANCELLED`, and the worker pool joins.
- `flvm[45]`: concurrent worker HTTP regression.
- FLEditor shutdown modal, diagnostics, and UIWeb smoke tests; modal smoke also
  asserts Fetch AbortController registration and host-wide abort ordering.
