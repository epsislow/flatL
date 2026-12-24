# FFI10 — Concurrency and Stress Regression

## Scope

FFI10 adds concurrent regression coverage for the existing FFI call engine. It
keeps the public API and handle model unchanged.

## Coverage

- Eight host threads share one library generation, symbol handle, signature,
  and call manager.
- Each thread performs 64 independent `start` / `wait` / `close` cycles.
- Each result is checked against the expected `s32` addition.
- A final call verifies that its symbol/library generation remains pinned after
  both public handles are closed, until the call handle itself is closed.
- Library diagnostics must report no retired generation and no active pins
  after all calls are closed.

## Commands

```sh
make ffi=1 test-ffi-stress
```

The target builds the existing native test fixture through `test-ffi-vm`, then
runs the standalone concurrent stress executable.

## Non-goals

- No forced cancellation of native worker threads.
- No change to FFI handle semantics or ABI signatures.
- This is a deterministic concurrency regression, not a performance benchmark.
