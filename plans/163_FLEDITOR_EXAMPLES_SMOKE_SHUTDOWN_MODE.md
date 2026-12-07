# 163 — FLEditor examples smoke: shutdown mode contract

The examples smoke test expected `flat_wasm_request_shutdown(..., [1])`, which
is `FLAT_RUNTIME_SHUTDOWN_DRAIN`. The current Stop behavior intentionally uses
`[2]`, `FLAT_RUNTIME_SHUTDOWN_CANCEL`: it stops new work, wakes blocked tasks,
and lets cooperative task cleanup execute. `DRAIN` only stops admission and
waits for existing work; it does not provide the runtime-wide task cancellation
semantics required by the Stop workflow.

Updated the stale source-contract assertion to expect mode `2`, consistent with
`shutdown_modal_smoke.mjs`, `FLAT_RUNTIME_SHUTDOWN_CANCEL`, and the actual
`onStop()` implementation.

Validation:
`node test/fleditor/examples_smoke.mjs`
