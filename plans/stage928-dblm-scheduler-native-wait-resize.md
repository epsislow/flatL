# Stage928 — DBLM scheduler-native waitResize

## Goal

Implement `dblm.waitResize(db, timeoutMs?)` without polling, sleeping in a loop, or blocking a FlatRuntime worker thread. The wait must observe the currently active resize and return its terminal lifecycle payload, an immediate snapshot when no resize is active, or a timeout result without cancelling the resize.

## Public contract

- `dblm.waitResize(db, timeoutMs?)` is available from a FlatRuntime-managed task.
- If a resize is active, suspend the calling task through the scheduler until the matching `resize.finished` or `resize.error` event wakes it.
- Omitted/zero timeout means wait indefinitely; positive timeout is milliseconds, capped at seven days.
- On completion return the same payload shape as `dblm.resizeState()`, with terminal status `finished` or `error`.
- On timeout return the same payload fields with `status = "timeout"` and `errMsg = null`; the resize continues.
- If no resize is active, return the latest `idle`, `finished`, or `error` snapshot immediately.
- Completion between state inspection and waiter registration must not be lost.

## Scheduler design

- Add a DBLM-specific wait descriptor to the task record, keyed by process-wide environment event source ID plus `resizeId`.
- The native bridge atomically registers the waiter under `scheduler_mutex`, marks the task `WAITING`, removes it from dispatch, and optionally arms the scheduler timer.
- The DBLM map-growth native operation signals matching waiters directly after recording its terminal state, independently of `task.spawnFor()` event queue delivery.
- Keep a bounded, generation-keyed terminal completion history in each FlatRuntime. Waiter registration checks this history under `scheduler_mutex` before parking; if the resize completed between the initial state read and registration, the saved terminal payload is returned immediately. If completion occurs after registration, the signal stores the terminal snapshot in the task record and wakes it.
- The waiter descriptor remains attached while the task is `RUNNABLE` so the retried native instruction can consume the exact terminal snapshot for the original `resizeId`, even if a later resize has already started. Timeout is detected from the scheduler-managed monotonic deadline when the native instruction is retried.
- Cancellation clears the waiter descriptor and timer. No worker blocks in `waitResize`, and no polling or `sleep` is used.

## Scope

- Native FlatRuntime scheduler integration only.
- Existing event names remain `resize.started`, `resize.finished`, and `resize.error`; event payload fields and short `status` values are unchanged.
- Does not change `mapGrow` policies, cross-FlatRuntime/cross-process scheduler fan-out, or WASM/browser scheduler validation.

## Validation

- Add regression #130 using a separate native thread to hold a read transaction while a FlatRuntime task performs `mapGrow(..., wait)`. Another task calls `waitResize`, first verifying timeout and then successful terminal wakeup.
- Run focused DBLM tests through #130, the core DBLM transaction/cursor tests, and docs generation.
- Record WASM/browser and full-suite coverage as not run unless explicitly performed.

### Stage928 validation results

- Native `flvm`, `flc`, and `run_tests` build with Clang and DBLM enabled: PASS; only the existing vendored LMDB unused-parameter warning remains.
- Native compile of `examples/dblm/31_wait_resize.fl`: PASS.
- Regression #130 repeated five times: PASS 5/5.
- Focused DBLM regressions #112–130: PASS 19/19; core DBLM #1–20: PASS 19/19.
- `make docs`: PASS (89 sections); `node --check docs/doc_site/js/doc-data.js`: PASS.
- WASM/FLEditor browser validation and the full suite were not run; `emcc` is unavailable in this environment.
