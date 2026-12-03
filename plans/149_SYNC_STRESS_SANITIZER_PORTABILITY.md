# 149 — Sync Phase I stress, sanitizer and portability checkpoint

## Status

Implemented as a partial Step 8 checkpoint in Archive 551. Stress coverage,
ASan/UBSan, TSan and the Emscripten single-thread synchronization shim were
validated. A real Emscripten WASM link remains blocked in this environment
because `emcc` is not installed; do not mark Phase I complete until that link
and browser/FLEditor execution are verified.

## Stress coverage

- Expanded the cross-primitive lifecycle program to start four child tasks
  that contend on the same Mutex, Resource Lock and Named Lock, register in a
  WaitGroup, share one Once initializer and increment one Atomic value.
- Added `sync#008`, which repeats both cooperative and native worker-pool
  runtime creation, task execution, result checks and direct runtime teardown
  five times. Each run verifies four terminal WaitGroup outcomes, exactly-one
  initialization, the final atomic count and pairwise unique handle IDs.
- The C harness accepts `FLAT_SYNC_STRESS_ROUNDS` from 1 to 100 for longer
  local stress runs. The committed test case uses five rounds.

## Sanitizers

- Built the focused runtime harness with `-fsanitize=address,undefined` and
  `-fno-omit-frame-pointer`.
- Ran ten complete cross-primitive stress rounds in both cooperative and
  worker-pool modes with leak detection and halt-on-error enabled.
- Built the same harness with `-fsanitize=thread` and ran five complete
  rounds. No ThreadSanitizer race report was emitted.
- These runs cover the mixed synchronization path and teardown. They are not
  a substitute for sanitizing every native/runtime test case.

## Cooperative / Emscripten single-thread branch

- Added `sync#009`, which compiles the complete runtime and Phase I sync
  integration program through the `__EMSCRIPTEN__` single-thread shim without
  pthread linkage. Four child tasks exercise all six primitives cooperatively.
- `make test-emscripten-no-pthreads` also passes its scheduler/thread-shim
  contract test.
- Actual `emcc` and a browser WASM runtime are unavailable in this environment.
  The actual `make fleditor-wasm` link and FLEditor browser smoke must still be
  run on a host with the Emscripten SDK.

## Validation

- `bin/run_tests 'sync[7-9]' -v -e` — PASS (3/3).
- `sync#008` — five rounds per mode; additional ASan/UBSan run: ten rounds per
  mode, PASS with leak detection enabled.
- TSan stress run — five rounds per mode, PASS with no race report.
- `make test-emscripten-no-pthreads` — PASS.
- `sync#009` — PASS, full runtime built without pthread linkage through the
  single-thread shim.
- Full `sync` and FLVM suites intentionally not run.
- Actual Emscripten WASM linking remains pending (`emcc` unavailable).

## Follow-up correction — Resource Lock key lifetime and FLVM harness

A mixed typed-key regression exposed that `sync.rlLock`, `sync.rlTryLock` and
`sync.rlUnlock` retained string-key pointers into the temporary parsed
`FlatValue` array after it was freed. String keys are now copied into owned
storage for the duration of the runtime callback and released on both success
and failure paths.

The FLVM aggregate case `flvm#178` also used the expanded `sync#003` C harness
against its smaller, older program fixture. Its Makefile target now compiles the
matching FLVM harness instead; the dedicated `sync#003` target remains paired
with the expanded sync fixture.

Validation after both corrections:
- `make -j2` — PASS.
- `bin/run_tests 'sync[3]' -v -e` — PASS.
- `bin/run_tests 'flvm[178]' -v -e` — PASS.
- The sync and FLVM tests each exercise cooperative and native worker-pool
  execution; the FLVM case additionally checks one-shot and FLEditor examples
  plus owner/waiter cancellation.

This is a focused correctness and test-wiring fix. It does not close Phase I:
actual Emscripten linking and FLEditor browser validation remain pending.

## Remaining Phase I work

1. Run `make fleditor-wasm` with the Emscripten SDK installed.
2. Run the FLEditor WASM example smoke in a browser and confirm the sync
   examples execute with the cooperative scheduler.
3. Optionally repeat sanitizer runs on additional individual primitive tests
   and on supported CI architectures.
4. Only after these checks, close Phase I and begin a separate Phase II plan
   for Read/Write Lock and Barrier.
