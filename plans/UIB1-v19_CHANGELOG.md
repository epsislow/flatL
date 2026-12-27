# UIB1-v19 — Runtime redraw pump for buffered terminal output

## Changes

- Public output append operations now invalidate the owning session's redraw
  generation after successfully queueing non-empty output.
- Reused the existing `runtime_uibash_poll_once()` scheduler pump to claim due
  redraw frames and flush the output buffer. No independent timer, thread, or
  scheduler was introduced.
- The first dirty frame is immediately eligible. Subsequent frames respect the
  configured per-session interval; omitted/zero means 1000 ms and positive
  values are exact milliseconds.
- Output queues that encounter terminal backpressure remain pending and are
  retried at a later eligible frame. A successful frame drains as much queued
  output as the nonblocking backend accepts.
- Runtime idle detection now keeps the existing bounded UIBASH pump active for
  either subscribed input or pending output. Input delivery is not throttled by
  redraw cadence.
- Added `019_runtime_redraw_pump`, a PTY/runtime integration regression for
  automatic output flush and the zero/default 1000 ms interval.
- Updated `plans/UIBASH_ROADMAP.md` and the UIBASH test-suite documentation.

## Not included

- No application `draw` callback or registered draw-operation manager yet.
- No widget registry or widget rendering.
- No xterm.js/WASM host redraw bridge; the native PTY path is the validated host.
- Explicit `uibash.flush()` remains available for immediate manual flushing.

## Validation

- `make flc -j2` — PASS; the `uibash=0` and `uibash=1` configurations were
  also invoked successfully.
- `make flvm -j2` — a full build passed once with the initial runtime-pump
  implementation. A later full rebuild after the final error-path hardening
  exceeded the 300-second execution limit; the final changed runtime object was
  compiled and linked by the focused runtime integration target below.
- `bin/run_tests uibash -v -o` — runner reports 19/19 PASS. The focused PTY
  integration test was also built and executed directly after the final changes.
- `make test-uibash-runtime-input-pump ...` and its test executable — PASS.
- `make test-uibash-redraw ...` and its test executable — PASS.
- `make test-uibash-runtime-redraw ...` and its test executable — PASS; direct
  execution confirms automatic first-frame flush and zero -> 1000 ms throttling.
- `git diff --check` — PASS.
- Patch application and archive integrity — PASS (verified against a fresh
  extraction of the UIB1-v18 ZIP).
