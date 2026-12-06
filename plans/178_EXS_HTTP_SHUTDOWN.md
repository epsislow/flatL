# Plan 178 — `exs_http` graceful shutdown workflows

## Goal

Complete the agreed advanced HTTP example sequence with examples 006–007.
Demonstrate the existing Task runtime DRAIN contract around synchronous HTTP
client calls without changing HTTP or runtime APIs.

## Examples

- `006_http_shutdown.fl`: spawn an HTTP worker, wait for its terminal result,
  verify `COMPLETED`, then call `task.shutdown()` and verify acceptance.
- `007_http_shutdown_busy.fl`: start a worker that performs a deliberately
  delayed HTTP request, request `task.shutdown()` while that request is still
  in flight, then wait for the worker and verify it reached `COMPLETED`.

## Test architecture

Extend `test/http/run_workflows.js` with deterministic shutdown endpoints. The
`/shutdown/slow` request remains open until the FlatL root calls
`/shutdown/release`. The root first calls `/shutdown/await-start`, which only
responds after the fixture has received the slow request; it then requests
DRAIN and releases the held response. The runner checks monotonic timestamps
to prove the shutdown output occurred after the slow request arrived and
before its response was released, as well as checking output order.

## Constraints

- Use only the documented synchronous HTTP client and `task.shutdown()` APIs.
- Do not add or imply an HTTP server/listener API.
- DRAIN stops new task admission and event dispatch but allows already-started
tasks to finish; it is not force cancellation.
- Keep request handles task-owned and close them after successful response.
- Preserve the existing `exs_http#1`–`#5` and `#8` cases.

## Validation

Compile both examples, run both deterministic fixture modes repeatedly, run the
focused `exs_http` suite, then run the FLEditor examples smoke test and docs
build. Do not run the full repository suite.
